import { dialog, ipcMain, type BrowserWindow } from 'electron'
import { execFile } from 'node:child_process'
import { access, mkdtemp, open, rm, writeFile } from 'node:fs/promises'
import { constants } from 'node:fs'
import { tmpdir } from 'node:os'
import { basename, join } from 'node:path'
import { promisify } from 'node:util'
import { connectUsbDevice, disconnectUsbDevice, listUsbDevices, sendTilesCommand } from './usb'
import { inspectFirmware, type FirmwareFile, type FirmwareResult, type FirmwareStatus } from '../firmwareProtocol'

const exec = promisify(execFile)
const sleep = (ms: number) => new Promise<void>(resolve => setTimeout(resolve, ms))
const isTiles = (d: { vendorId: number; productId: number }) =>
  (d.vendorId === 0x1209 && d.productId === 0x0001) || (d.vendorId === 0x2e8a && d.productId === 0x100a)
const isBoot = (d: { vendorId: number; productId: number }) =>
  d.vendorId === 0x2e8a && (d.productId === 0x000f || d.productId === 0x0003)

let updating = false
const pending = new Set<Promise<unknown>>()
export const firmwareBusy = () => updating

// Gate every normal USB IPC, including sample uploads and reconnection, while
// the firmware updater owns the transport. Existing operations finish first.
export function normalUsb<T>(operation: () => Promise<T>): Promise<T> {
  if (updating) return Promise.reject(new Error('Firmware update in progress'))
  const request = Promise.resolve().then(operation)
  pending.add(request)
  void request.then(() => pending.delete(request), () => pending.delete(request))
  return request
}

async function drainUsb() {
  let timer: ReturnType<typeof setTimeout> | undefined
  try {
    await Promise.race([Promise.allSettled([...pending]), new Promise<never>((_, reject) => {
      timer = setTimeout(() => reject(new Error('USB is still busy. Stop playback/uploads, reconnect and try again.')), 15000)
    })])
  } finally { clearTimeout(timer) }
}

async function findPicotool(): Promise<string> {
  // Finder-launched Electron apps often do not inherit Homebrew's PATH.
  const paths = process.platform === 'darwin' ? ['/opt/homebrew/bin/picotool', '/usr/local/bin/picotool'] : []
  const candidates = [...paths, 'picotool']
  for (const tool of candidates) {
    try {
      if (tool !== 'picotool') await access(tool, constants.X_OK)
      const { stdout } = await exec(tool, ['version'], { timeout: 5000 })
      if (!/picotool\s+v?2\./i.test(stdout)) continue
      return tool
    } catch { /* try the next installed binary */ }
  }
  throw new Error('Install picotool 2.x before updating. On macOS: brew install picotool')
}

async function readInfo() {
  const rows = await sendTilesCommand('INFO', true)
  const error = rows.find(row => row.startsWith('ERR '))
  if (error) throw new Error(error)
  const fields = Object.fromEntries(rows.filter(row => row.includes('=')).map(row => {
    const at = row.indexOf('='); return [row.slice(0, at), row.slice(at + 1)]
  }))
  if (!fields.firmware || fields.simulator === '1') throw new Error('Physical TILES firmware identity is unavailable.')
  return fields
}

export function registerFirmwareIpc(getWindow: () => BrowserWindow | null, simulated: boolean) {
  let selected: { summary: FirmwareFile; bytes: Buffer } | null = null
  let selecting = false
  function report(status: FirmwareStatus) { getWindow()?.webContents.send('firmware:status', status) }

  ipcMain.handle('firmware:choose', async (): Promise<FirmwareFile | null> => {
    if (simulated || updating || selecting) throw new Error('Firmware file selection is unavailable.')
    selecting = true
    selected = null
    try {
      const owner = getWindow()
      if (!owner) throw new Error('No companion window.')
      const choice = await dialog.showOpenDialog(owner, { title: 'Select TILES firmware', properties: ['openFile'], filters: [{ name: 'UF2 firmware', extensions: ['uf2'] }] })
      if (choice.canceled || !choice.filePaths[0]) return null
      const path = choice.filePaths[0]
      const handle = await open(path, 'r')
      let bytes: Buffer
      try {
        const stat = await handle.stat()
        if (!stat.isFile() || stat.size < 512 || stat.size > 16 * 1024 * 1024) throw new Error('Select a regular UF2 file of at most 16 MB.')
        bytes = Buffer.alloc(stat.size)
        const result = await handle.read(bytes, 0, bytes.length, 0)
        if (result.bytesRead !== bytes.length || (await handle.stat()).size !== bytes.length) throw new Error('Firmware file changed during selection; select it again.')
      } finally { await handle.close() }
      const summary = inspectFirmware(basename(path), bytes)
      selected = { summary, bytes }
      return summary
    } finally { selecting = false }
  })

  ipcMain.handle('firmware:install', async (): Promise<FirmwareResult> => {
    if (simulated || updating || selecting || !selected) throw new Error('Select a trusted firmware file for physical TILES first.')
    const image = selected
    updating = true
    let directory: string | undefined
    let rebootRequested = false
    let verified = false
    try {
      report({ phase: 'checking', message: 'Checking the updater and connected TILES…' })
      const tool = await findPicotool()
      await drainUsb()
      const devices = await listUsbDevices()
      const boards = devices.filter(isTiles)
      if (boards.length !== 1 || devices.some(isBoot)) throw new Error('Connect exactly one TILES and disconnect any other Pico/BOOTSEL devices before updating.')
      const board = boards[0]
      await connectUsbDevice(board.vendorId, board.productId)
      const before = await readInfo()
      const owner = getWindow()
      if (!owner) throw new Error('No companion window.')
      const confirmation = await dialog.showMessageBox(owner, {
        type: 'warning', title: 'Install TILES firmware', buttons: ['Cancel', 'Install firmware'], defaultId: 0, cancelId: 0,
        message: `Install ${image.summary.name} on TILES ${before.unit ?? '(unit unknown)'}?`,
        detail: `Current firmware: ${before.firmware}. Only use a team-approved UF2 for this exact hardware and unit. Back up important settings, presets and samples first. The app cannot verify model compatibility or preserve data across firmware revisions. Keep USB and power connected.`,
      })
      if (confirmation.response !== 1) return { outcome: 'cancelled' }
      // Check again after the confirmation; do not flash an ambiguous target.
      const fresh = await listUsbDevices()
      const still = fresh.filter(isTiles)
      if (still.length !== 1 || fresh.some(isBoot) || still[0].vendorId !== board.vendorId || still[0].productId !== board.productId || still[0].serialNumber !== board.serialNumber) throw new Error('Connected devices changed; try again.')
      const current = await readInfo()
      if (current.unit !== before.unit || current.firmware !== before.firmware) throw new Error('TILES identity changed; try again.')
      directory = await mkdtemp(join(tmpdir(), 'tiles-firmware-'))
      const path = join(directory, 'image.uf2')
      await writeFile(path, image.bytes, { flag: 'wx', mode: 0o600 })
      report({ phase: 'bootloader', message: 'Restarting TILES into BOOTSEL…' })
      rebootRequested = true
      const [reply] = await sendTilesCommand('REBOOT BOOTSEL')
      if (reply !== 'OK') throw new Error(`TILES refused BOOTSEL: ${reply ?? 'no reply'}`)
      await disconnectUsbDevice()
      let boot: Awaited<ReturnType<typeof listUsbDevices>>[number] | undefined
      const deadline = Date.now() + 20000
      while (Date.now() < deadline) {
        const all = await listUsbDevices()
        const candidates = all.filter(isBoot)
        if (candidates.length > 1 || (candidates.length === 1 && candidates[0].productId !== 0x000f)) throw new Error('Unexpected bootloader device; no firmware written.')
        if (candidates.length === 1 && !all.some(isTiles)) { boot = candidates[0]; break }
        await sleep(350)
      }
      if (!boot) throw new Error('RP2350 BOOTSEL did not appear. No firmware written.')
      // Restrict picotool to the RP2350 bootloader and its serial, if available.
      // Without a serial, picotool itself rejects ambiguous device selection.
      const target = ['--vid', '0x2e8a', '--pid', '0x000f']
      if (boot.serialNumber) target.push('--ser', boot.serialNumber)
      await exec(tool, ['info', ...target], { timeout: 15000, maxBuffer: 1024 * 1024 })
      const latest = await listUsbDevices()
      const boots = latest.filter(isBoot)
      if (boots.length !== 1 || boots[0].productId !== boot.productId || boots[0].serialNumber !== boot.serialNumber || latest.some(isTiles)) throw new Error('USB targets changed; no firmware written.')
      report({ phase: 'flashing', message: 'Writing and verifying firmware. Do not unplug TILES or close the app.' })
      // No shell, no mass erase, and no flash-write timeout that could kill an
      // otherwise healthy update. -v verifies before -x reboots into the image.
      await exec(tool, ['load', '-v', '-x', path, ...target], { maxBuffer: 4 * 1024 * 1024 })
      verified = true
      selected = null
      report({ phase: 'reconnecting', message: 'Flash verified. Waiting for TILES to reconnect…' })
      const reconnectDeadline = Date.now() + 25000
      while (Date.now() < reconnectDeadline) {
        const all = await listUsbDevices()
        const candidates = all.filter(isTiles)
        if (candidates.length > 1 || all.some(isBoot)) { await sleep(450); continue }
        if (candidates.length === 1 && (!board.serialNumber || candidates[0].serialNumber === board.serialNumber)) {
          try {
            await connectUsbDevice(candidates[0].vendorId, candidates[0].productId)
            const after = await readInfo()
            if (before.unit && after.unit !== before.unit) {
              return { outcome: 'verified', firmware: after.firmware, warning: `Firmware verified, but unit identity changed (${before.unit} → ${after.unit ?? 'unknown'}). Check the build's TILES_UNIT setting.` }
            }
            return { outcome: 'verified', firmware: after.firmware }
          } catch { await disconnectUsbDevice() }
        }
        await sleep(450)
      }
      return { outcome: 'verified', warning: 'Flash verified, but TILES has not answered INFO. Reconnect manually and verify the running firmware.' }
    } catch (error) {
      if (verified) return { outcome: 'verified', warning: `Flash verified; reconnection could not be confirmed: ${String(error)}` }
      const detail = error instanceof Error ? error.message : String(error)
      throw new Error(rebootRequested ? `${detail}\nUpdate not confirmed. Keep power connected. If TILES remains in BOOTSEL, use a known-good unit-specific UF2 and your team's recovery procedure.` : detail)
    } finally {
      if (directory) await rm(directory, { recursive: true, force: true }).catch(() => {})
      updating = false
    }
  })
}
