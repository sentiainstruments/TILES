/* Types for wavetable.js (README.md, "Wavetables"). */
export declare const WT_FRAMES: 8;
export declare const WT_FRAME_SAMPLES: 1024;
export declare const WT_BYTES: 16384;
export declare const WT_NAME_MAX: 23;
export declare const WT_DEFAULT_CYCLE: 2048;
/** The 16,384 bytes WAVETABLE PUT sends, from mono samples (-1..1), cycle after cycle. */
export declare function wavetableFromSamples(samples: Float32Array | number[], cycle?: number): Uint8Array;
/** zlib's CRC-32. */
export declare function crc32(bytes: Uint8Array): number;
/** A slot name TILES takes. */
export declare function wavetableName(text: string): string;
/** `WAVETABLE PUT <slot> <crc> <name>`: send it, then the bytes, then read OK or ERR. */
export declare function wavetablePutCommand(slot: number, name: string, bytes: Uint8Array): string;
/** WAVETABLE GET's lines (before OK) back to bytes. */
export declare function wavetableFromGetLines(lines: string[]): Uint8Array;
/** Eight frames of 1024 samples (-1..1), to draw. */
export declare function wavetableFrames(bytes: Uint8Array): Float32Array[];
