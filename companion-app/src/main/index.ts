import { putPreset, uploadDrumSample } from './usb'
import {app, BrowserWindow, ipcMain,} from 'electron'
import { dirname, join,} from 'node:path'
import {  fileURLToPath,} from 'node:url'
import { usb } from 'usb'
import { connectUsbDevice, disconnectUsbDevice, listUsbDevices, sendTilesCommand,} from './usb'
import { mockCommand, mockDevice } from './mockUsb'
import { registerProjectIpc } from './projectFiles'
import { firmwareBusy, normalUsb, registerFirmwareIpc } from './firmware'




const __dirname = dirname(
  fileURLToPath(import.meta.url),
)

let mainWindow: BrowserWindow | null = null
const isMock = process.env.TILES_MOCK === '1'

function createWindow() {
  mainWindow = new BrowserWindow({
    width: 1200,
    height: 800,
    minWidth: 900,
    minHeight: 600,
    show: false,

    webPreferences: {
      preload: join(__dirname, 'preload.mjs'),
      contextIsolation: true,
      nodeIntegration: false,
    },
  })

  mainWindow.on('close', event => { if (firmwareBusy()) event.preventDefault() })

  mainWindow.once('ready-to-show', () => {
    mainWindow?.maximize()
    mainWindow?.show()
  })

  if (process.env.VITE_DEV_SERVER_URL) {
    mainWindow.loadURL(
      process.env.VITE_DEV_SERVER_URL,
    )
  } else {
    mainWindow.loadFile(
      'dist/index.html',
    )
  }
}

async function sendUsbList() {
  if (firmwareBusy()) return
  const devices =
    await listUsbDevices()
  if (firmwareBusy()) return

  mainWindow?.webContents.send(
    'usb:changed',
    devices,
  )
}

app.whenReady().then(() => {
  registerProjectIpc(() => mainWindow)
  registerFirmwareIpc(() => mainWindow, isMock)
  ipcMain.handle(
    'usb:list',
    async () => {
      if (isMock) {
        return [mockDevice]
      }
      return normalUsb(listUsbDevices)
    },
  )

  ipcMain.handle(
    'usb:connect',
    async (
      _event,
      vendorId: number,
      productId: number,
    ) => {
      if (isMock) {
        return { connected: true, ...mockDevice }
      }
      return normalUsb(() => connectUsbDevice(vendorId, productId))
    },
  )

  ipcMain.handle(
    'usb:disconnect',
    async () => {
      if (isMock) {
        return { connected: false }
      }
      return normalUsb(disconnectUsbDevice)
    },
  )

  // usb v3 / WebUSB events
  usb.addEventListener(
    'connect',
    () => {
      void sendUsbList()
    },
  )

  usb.addEventListener(
    'disconnect',
    () => {
      void sendUsbList()
    },
  )
  ipcMain.handle('usb:preset-put', async (_event, slot: unknown, bytes: unknown) => {
    if (isMock) throw new Error('Saving a sound requires physical TILES')
    return normalUsb(() => putPreset(slot, bytes))
  })
  ipcMain.handle('usb:sample-upload', async (_event, sample: unknown) => {
    if (isMock) throw new Error('Sample upload requires physical TILES')
    return normalUsb(() => uploadDrumSample(sample))
  })
  ipcMain.handle(
  'usb:command',
  async (_event, command: string, multiLine = false) => {
    if (isMock) {
      return mockCommand(command, multiLine)
    }

    return normalUsb(() => sendTilesCommand(command, multiLine))
  }
)

  createWindow()
})

app.on('before-quit', event => { if (firmwareBusy()) event.preventDefault() })

app.on(
  'window-all-closed',
  () => {
    if (
      process.platform !== 'darwin'
    ) {
      app.quit()
    }
  },
)

app.on(
  'activate',
  () => {
    if (
      BrowserWindow
        .getAllWindows()
        .length === 0
    ) {
      createWindow()
    }
  },
)