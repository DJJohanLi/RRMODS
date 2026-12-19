/*
 * RRMODS Studio: a small, dependency-free ZIP reader for release archives.
 * Copyright (C) 2026 Johan Li and contributors. GPL-3.0-or-later.
 * Reads the central directory, refuses ZIP64, encryption and unknown methods,
 * and checks each extracted entry's size and CRC-32. Works in browsers and Node.
 */

const textEncoder = new TextEncoder();
/** Bytes from a Uint8Array, ArrayBuffer, typed-array view or text (UTF-8). Shared with Install. */
export function toBytes(value) {
  if (value instanceof Uint8Array) return value;
  if (value instanceof ArrayBuffer) return new Uint8Array(value);
  if (ArrayBuffer.isView(value)) return new Uint8Array(value.buffer, value.byteOffset, value.byteLength);
  if (typeof value === "string") return textEncoder.encode(value);
  throw new TypeError("Expected bytes or text.");
}
export const MAX_ZIP = 8 * 1024 * 1024;
const MAX_FILE = 8 * 1024 * 1024;
const textDecoder = new TextDecoder();
export const normalizeEntry = (path) => String(path).replaceAll("\\", "/").replace(/^\.\//, "").replace(/\/$/, "");

function crcTable() {
  const table = new Uint32Array(256);
  for (let n = 0; n < 256; n++) {
    let c = n;
    for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
    table[n] = c >>> 0;
  }
  return table;
}
const CRC_TABLE = crcTable();
export function crc32(data) {
  let c = 0xffffffff;
  for (const b of data) c = CRC_TABLE[(c ^ b) & 255] ^ (c >>> 8);
  return (c ^ 0xffffffff) >>> 0;
}
function zipView(input) {
  const data = toBytes(input);
  if (data.length > MAX_ZIP) throw new Error(`ZIP is too large (limit ${MAX_ZIP} bytes).`);
  return { data, view: new DataView(data.buffer, data.byteOffset, data.byteLength) };
}
function u16(view, p) { return view.getUint16(p, true); }
function u32(view, p) { return view.getUint32(p, true); }
export function readEntries(input) {
  const { data, view } = zipView(input);
  let eocd = -1;
  for (let p = data.length - 22; p >= Math.max(0, data.length - 65557); p--) {
    if (u32(view, p) === 0x06054b50 && p + 22 + u16(view, p + 20) <= data.length) { eocd = p; break; }
  }
  if (eocd < 0) throw new Error("Not a valid ZIP: end-of-central-directory record not found.");
  if (u16(view, eocd + 4) || u16(view, eocd + 6) || u16(view, eocd + 8) !== u16(view, eocd + 10)) {
    throw new Error("Multi-disk ZIPs are not supported.");
  }
  const count = u16(view, eocd + 10), total = u32(view, eocd + 12), start = u32(view, eocd + 16);
  if (count === 0xffff || total === 0xffffffff || start === 0xffffffff || start + total > eocd) {
    throw new Error("ZIP64 or an invalid ZIP directory is not supported.");
  }
  const entries = [];
  let p = start;
  for (let i = 0; i < count; i++) {
    if (p + 46 > data.length || u32(view, p) !== 0x02014b50) throw new Error("Invalid ZIP central directory.");
    if (p + 46 + u16(view, p + 28) + u16(view, p + 30) + u16(view, p + 32) > data.length) throw new Error("Truncated ZIP central directory entry.");
    const flags = u16(view, p + 8), method = u16(view, p + 10), compressedSize = u32(view, p + 20), size = u32(view, p + 24);
    const nameLength = u16(view, p + 28), extraLength = u16(view, p + 30), commentLength = u16(view, p + 32), offset = u32(view, p + 42);
    if (compressedSize === 0xffffffff || size === 0xffffffff || offset === 0xffffffff) throw new Error("ZIP64 entries are not supported.");
    const name = textDecoder.decode(data.subarray(p + 46, p + 46 + nameLength));
    entries.push({ name, flags, method, compressedSize, size, offset, crc: u32(view, p + 16), index: i });
    p += 46 + nameLength + extraLength + commentLength;
  }
  return { data, view, entries };
}

/* Browser DecompressionStream is optional. The small raw-deflate decoder below
 * is used when it is absent, or when a browser rejects an otherwise valid stream. */
function bitReader(data) {
  let at = 0, bit = 0;
  return {
    read(n) {
      let v = 0;
      for (let i = 0; i < n; i++) {
        if (at >= data.length) throw new Error("Truncated deflate stream.");
        v |= ((data[at] >>> bit) & 1) << i;
        if (++bit === 8) { bit = 0; at++; }
      }
      return v;
    },
    align() { if (bit) { bit = 0; at++; } },
    position() { return at; },
    skip(n) { if (at + n > data.length) throw new Error("Truncated deflate stream."); at += n; },
    byte() { if (at >= data.length) throw new Error("Truncated deflate stream."); return data[at++]; },
  };
}
function reversed(value, n) { let r = 0; for (let i = 0; i < n; i++) r = (r << 1) | ((value >>> i) & 1); return r; }
function huffman(lengths) {
  const count = new Uint16Array(16);
  for (const n of lengths) if (n) count[n]++;
  const next = new Uint16Array(16);
  let code = 0;
  for (let n = 1; n < 16; n++) { code = (code + count[n - 1]) << 1; next[n] = code; }
  const table = new Map();
  for (let symbol = 0; symbol < lengths.length; symbol++) if (lengths[symbol]) {
    const n = lengths[symbol];
    table.set(`${n}:${reversed(next[n]++, n)}`, symbol);
  }
  return { table, max: Math.max(...lengths) };
}
function decodeSymbol(reader, tree) {
  let code = 0;
  for (let n = 1; n <= tree.max; n++) {
    code |= reader.read(1) << (n - 1);
    const symbol = tree.table.get(`${n}:${code}`);
    if (symbol !== undefined) return symbol;
  }
  throw new Error("Invalid deflate Huffman code.");
}
const LENGTH_BASE = [3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258];
const LENGTH_EXTRA = [0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0];
const DIST_BASE = [1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577];
const DIST_EXTRA = [0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13];
function inflateRaw(compressed, expected) {
  if (expected > MAX_FILE) throw new Error(`ZIP entry is too large (limit ${MAX_FILE} bytes).`);
  const reader = bitReader(compressed), output = new Uint8Array(expected);
  let at = 0, final = false;
  const put = (b) => { if (at >= expected) throw new Error("Deflate output exceeds its declared size."); output[at++] = b; };
  while (!final) {
    final = reader.read(1) === 1;
    const type = reader.read(2);
    if (type === 0) {
      reader.align();
      const n = reader.byte() | (reader.byte() << 8), inverse = reader.byte() | (reader.byte() << 8);
      if ((n ^ 0xffff) !== inverse) throw new Error("Invalid uncompressed deflate block.");
      for (let i = 0; i < n; i++) put(reader.byte());
    } else if (type === 1 || type === 2) {
      let lit, dist;
      if (type === 1) {
        const lengths = new Uint8Array(288);
        for (let i = 0; i <= 143; i++) lengths[i] = 8;
        for (let i = 144; i <= 255; i++) lengths[i] = 9;
        for (let i = 256; i <= 279; i++) lengths[i] = 7;
        for (let i = 280; i < 288; i++) lengths[i] = 8;
        lit = huffman(lengths); dist = huffman(new Uint8Array(32).fill(5));
      } else {
        const nl = reader.read(5) + 257, nd = reader.read(5) + 1, nc = reader.read(4) + 4;
        if (nl > 286 || nd > 32) throw new Error("Invalid deflate code counts.");
        const order = [16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15];
        const lengths = new Uint8Array(19);
        for (let i = 0; i < nc; i++) lengths[order[i]] = reader.read(3);
        const codeTree = huffman(lengths), all = new Uint8Array(nl + nd);
        for (let i = 0; i < all.length;) {
          const symbol = decodeSymbol(reader, codeTree);
          if (symbol <= 15) all[i++] = symbol;
          else {
            let count, value = 0;
            if (symbol === 16) { if (!i) throw new Error("Invalid repeated deflate code."); count = reader.read(2) + 3; value = all[i - 1]; }
            else if (symbol === 17) count = reader.read(3) + 3;
            else if (symbol === 18) count = reader.read(7) + 11;
            else throw new Error("Invalid deflate code-length symbol.");
            if (i + count > all.length) throw new Error("Deflate code lengths overflow.");
            all.fill(value, i, i + count); i += count;
          }
        }
        lit = huffman(all.subarray(0, nl)); dist = huffman(all.subarray(nl));
      }
      for (;;) {
        const symbol = decodeSymbol(reader, lit);
        if (symbol < 256) put(symbol);
        else if (symbol === 256) break;
        else {
          if (symbol > 285) throw new Error("Invalid deflate length.");
          const n = LENGTH_BASE[symbol - 257] + reader.read(LENGTH_EXTRA[symbol - 257]);
          const ds = decodeSymbol(reader, dist);
          if (ds > 29) throw new Error("Invalid deflate distance.");
          const distance = DIST_BASE[ds] + reader.read(DIST_EXTRA[ds]);
          if (distance > at) throw new Error("Deflate distance precedes output.");
          for (let i = 0; i < n; i++) put(output[at - distance]);
        }
      }
    } else throw new Error("Reserved deflate block type.");
  }
  if (at !== expected) throw new Error(`Deflate size mismatch: expected ${expected}, got ${at}.`);
  return output;
}
async function streamInflate(compressed, expected) {
  if (typeof DecompressionStream !== "function") throw new Error("DecompressionStream unavailable.");
  const stream = new Blob([compressed]).stream().pipeThrough(new DecompressionStream("deflate-raw"));
  const reader = stream.getReader();
  const output = new Uint8Array(expected);
  let offset = 0;
  try {
    while (true) {
      const { done, value } = await reader.read();
      if (done) break;
      if (offset + value.length > expected) throw new Error("Deflate output exceeds its declared size.");
      output.set(value, offset);
      offset += value.length;
    }
    if (offset !== expected) throw new Error("Deflate output size does not match its header.");
    return output;
  } finally { await reader.cancel().catch(() => {}); }
}
export async function extractEntry(zip, entry) {
  const { data, view } = zip;
  if ((entry.flags & 1) || (entry.flags & 0x40)) throw new Error(`Encrypted ZIP entry refused: ${entry.name}`);
  if (entry.size > MAX_FILE || entry.compressedSize > MAX_FILE) throw new Error(`ZIP entry too large: ${entry.name}`);
  const p = entry.offset;
  if (p + 30 > data.length || u32(view, p) !== 0x04034b50) throw new Error(`Invalid local ZIP header: ${entry.name}`);
  const start = p + 30 + u16(view, p + 26) + u16(view, p + 28);
  if (start + entry.compressedSize > data.length) throw new Error(`Truncated ZIP entry: ${entry.name}`);
  const compressed = data.subarray(start, start + entry.compressedSize);
  let result;
  if (entry.method === 0) {
    if (entry.size !== entry.compressedSize) throw new Error(`Stored ZIP size mismatch: ${entry.name}`);
    result = compressed.slice();
  } else if (entry.method === 8) {
    try { result = await streamInflate(compressed, entry.size); }
    catch (nativeError) {
      try { result = inflateRaw(compressed, entry.size); }
      catch (fallbackError) { throw new Error(`Cannot inflate ${entry.name}: ${fallbackError.message}`, { cause: nativeError }); }
    }
  } else throw new Error(`Unsupported ZIP compression method ${entry.method}: ${entry.name}`);
  if (result.length !== entry.size || crc32(result) !== entry.crc) throw new Error(`ZIP integrity check failed: ${entry.name}`);
  return result;
}
