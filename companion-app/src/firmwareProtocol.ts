export type FirmwareFile = { name: string; bytes: number; blocks: number; family: string }
export type FirmwareStatus = { phase: 'checking' | 'bootloader' | 'flashing' | 'reconnecting'; message: string }
export type FirmwareResult = { outcome: 'cancelled' } | { outcome: 'verified'; firmware?: string; warning?: string }

// Validate in Electron's main process, not just in the renderer. This is a
// deliberately conservative container check, not a product signature check.
export function inspectFirmware(name: string, bytes: Uint8Array): FirmwareFile {
  if (!/\.uf2$/i.test(name) || !bytes.length || bytes.length > 16 * 1024 * 1024 || bytes.length % 512) throw new Error('Select a complete UF2 file (512-byte blocks, up to 16 MB).')
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength)
  const total = bytes.length / 512
  const seen = new Set<number>(), addresses = new Set<number>()
  let workaround = 0
  for (let i = 0; i < total; i++) {
    const word = (offset: number) => view.getUint32(i * 512 + offset, true)
    if (word(0) !== 0x0a324655 || word(4) !== 0x9e5d5157 || word(508) !== 0x0ab16f30) throw new Error(`Bad UF2 magic in block ${i + 1}.`)
    const flags = word(8), family = word(28), address = word(12)
    if (!(flags & 0x2000) || (flags & 1) || word(16) !== 256 || address % 256 || address < 0x10000000 || address + 256 > 0x12000000) throw new Error(`Unsupported UF2 flash block ${i + 1}.`)
    // Pico SDK's optional RP2350-E10 workaround is one leading Absolute
    // block. Accept only its documented numbering and ignore-extension tag;
    // picotool handles the workaround, never manually write that block.
    if (i === 0 && family === 0xe48bff57 && word(20) === 0 && word(24) === 2 && (flags & 0x8000) && word(288) === 0x9957e304) {
      workaround = 1; continue
    }
    if (family !== 0xe48bff59) throw new Error('Only RP2350 Arm Secure application UF2 images are accepted. Mixed-family or older unmarked workaround files need review by the firmware team.')
    const count = word(24), block = word(20)
    if (count !== total - workaround || block >= count || seen.has(block) || addresses.has(address)) throw new Error('Invalid UF2 block numbering or overlapping flash addresses.')
    seen.add(block); addresses.add(address)
  }
  if (!seen.size || !addresses.has(0x10000000)) throw new Error('UF2 does not contain a flash application starting at 0x10000000.')
  return { name, bytes: bytes.length, blocks: seen.size, family: 'RP2350 Arm Secure' }
}
