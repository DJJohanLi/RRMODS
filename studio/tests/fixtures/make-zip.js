/* Test helper: build a small stored (uncompressed) ZIP from { name: text } in memory. */
import { createHash } from "node:crypto";
import { crc32 } from "../../js/zip.js";

export function makeZip(files) {
  const encoder = new TextEncoder();
  const local = [], central = [];
  let offset = 0;
  for (const [name, text] of Object.entries(files)) {
    const nameBytes = encoder.encode(name), data = encoder.encode(text), crc = crc32(data);
    const header = new DataView(new ArrayBuffer(30));
    header.setUint32(0, 0x04034b50, true); header.setUint16(4, 20, true);
    header.setUint32(14, crc, true); header.setUint32(18, data.length, true); header.setUint32(22, data.length, true);
    header.setUint16(26, nameBytes.length, true);
    local.push(new Uint8Array(header.buffer), nameBytes, data);
    const entry = new DataView(new ArrayBuffer(46));
    entry.setUint32(0, 0x02014b50, true); entry.setUint16(4, 20, true); entry.setUint16(6, 20, true);
    entry.setUint32(16, crc, true); entry.setUint32(20, data.length, true); entry.setUint32(24, data.length, true);
    entry.setUint16(28, nameBytes.length, true); entry.setUint32(42, offset, true);
    central.push(new Uint8Array(entry.buffer), nameBytes);
    offset += 30 + nameBytes.length + data.length;
  }
  const size = central.reduce((n, part) => n + part.length, 0);
  const end = new DataView(new ArrayBuffer(22));
  end.setUint32(0, 0x06054b50, true);
  end.setUint16(8, Object.keys(files).length, true); end.setUint16(10, Object.keys(files).length, true);
  end.setUint32(12, size, true); end.setUint32(16, offset, true);
  const parts = [...local, ...central, new Uint8Array(end.buffer)];
  const out = new Uint8Array(parts.reduce((n, part) => n + part.length, 0));
  let at = 0;
  for (const part of parts) { out.set(part, at); at += part.length; }
  return out;
}

export const sha256 = (data) => createHash("sha256").update(data).digest("hex");

/** The five files a release ships, with a firmware line in RRMODS.txt's header. */
export function releaseFiles(extra = {}, firmware = "1.08") {
  return {
    "autoexec.bin": "binary", "RRMODS.txt": `# RRMODS test settings for the Pioneer XDJ-RR (firmware ${firmware}).\nrrfx = on\n`,
    "README.md": "readme", LICENSE: "licence", "THIRD_PARTY_NOTICES.md": "notices", ...extra,
  };
}
