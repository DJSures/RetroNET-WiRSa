/*
 * The receiving side of XMODEM, YMODEM and ZMODEM, as terminal programs have it. Some blocks are refused on purpose, to
 * see that they are repeated.
 */
const crc16 = data => { let s = 0; for (const b of data) { s ^= b << 8; for (let i = 0; i < 8; i++) s = (s & 0x8000 ? s << 1 ^ 0x1021 : s << 1) & 0xFFFF; } return s; };

export const receive = (way, serial) => way === 'Z' ? zmodem(serial) : way === 'Y' ? ymodem(serial) : xmodem(serial).then(data => [{ data }]);

const byte = async (serial, patience = 15000) => (await serial.bytes(1, patience))[0];

async function xmodem(serial, isFirst = true) {

  const parts = [];
  let number = isFirst ? 1 : 0, refused = false, count = 0;

  serial.write('C');

  while (true) {

    const kind = await byte(serial);

    if (kind === 4) { serial.write('\x06'); return Buffer.concat(parts); }
    if (kind !== 1 && kind !== 2) throw new Error(`Block begins with ${kind}`);

    const size = kind === 2 ? 1024 : 128, head = await serial.bytes(2), data = Buffer.from(await serial.bytes(size)), sum = await serial.bytes(2);

    if (sum.readUInt16BE() !== crc16(data)) throw new Error('Wrong CRC');
    if (count++ === 5 && !refused) { refused = true; serial.write('\x15'); continue; }
    if (head[0] !== number || head[1] !== 255 - number) throw new Error(`Block ${head[0]} instead of ${number}`);

    serial.write('\x06');
    parts.push(data);
    number = number + 1 & 255;

    if (!isFirst && number === 1) return data;
  }
}

async function ymodem(serial) {

  const files = [];

  while (true) {

    const head = await xmodem(serial, false), name = head.toString('latin1', 0, head.indexOf(0));

    if (!name) return files;

    const size = parseInt(head.toString('latin1', name.length + 1), 10);

    files.push({ name, data: (await xmodem(serial)).subarray(0, size) });
  }
}

/* ---------------------------------------------------------------- ZMODEM */

const crc32 = (data, start = 0) => { let s = ~start; for (const b of data) { s ^= b; for (let i = 0; i < 8; i++) s = s & 1 ? s >>> 1 ^ 0xEDB88320 : s >>> 1; } return ~s >>> 0; };

async function zmodem(serial) {

  const files = [];
  let file = null, errors = 0;

  const header = (type, value = 0) => {

    const b = Buffer.from([type, value & 255, value >> 8 & 255, value >> 16 & 255, value >>> 24]), s = crc16(b);

    serial.write(`**\x18B${b.toString('hex')}${s.toString(16).padStart(4, '0')}\r\n\x11`);
  };

  const plain = async () => {

    const b = await byte(serial, 40000);

    if (b !== 0x18) return { b };

    const c = await byte(serial);

    return c >= 0x68 && c <= 0x6B ? { end: c } : { b: c ^ 0x40 };
  };

  const next = async () => {

    while (true) {

      if (await byte(serial, 40000) !== 0x2A) continue;

      let b = await byte(serial);

      while (b === 0x2A) b = await byte(serial);

      if (b !== 0x18) continue;

      const kind = String.fromCharCode(await byte(serial));

      if (kind === 'B') { const h = Buffer.from((await serial.bytes(14)).toString('latin1'), 'hex'); if (crc16(h) === 0) return { type: h[0], value: h.readUInt32LE(1), kind }; continue; }

      const bytes = [];

      for (let i = 0; i < (kind === 'C' ? 9 : 7); i++) bytes.push((await plain()).b);

      const h = Buffer.from(bytes);

      if (kind === 'C' ? crc32(h.subarray(0, 5)) === h.readUInt32LE(5) : crc16(h) === 0) return { type: h[0], value: h.readUInt32LE(1), kind };
    }
  };

  const piece = async kind => {

    const bytes = [];

    while (true) {

      const p = await plain();

      if (p.end === undefined) { bytes.push(p.b); continue; }

      const sum = [];

      for (let i = 0; i < (kind === 'C' ? 4 : 2); i++) sum.push((await plain()).b);

      const data = Buffer.from(bytes), all = Buffer.concat([data, Buffer.from([p.end])]);

      return { data, end: p.end, isGood: kind === 'C' ? crc32(all) === Buffer.from(sum).readUInt32LE() : crc16(all) === Buffer.from(sum).readUInt16BE() };
    }
  };

  while (true) {

    const h = await next();

    if (h.type === 0) header(1, (files.length ? 0x20 : 0x21) << 24);

    if (h.type === 4) {

      const p = await piece(h.kind), end = p.data.indexOf(0);

      file = { name: p.data.toString('latin1', 0, end), size: parseInt(p.data.toString('latin1', end + 1), 10), parts: [], at: 0 };
      header(9, 0);
    }

    if (h.type === 10) {

      if (h.value !== file.at) { header(9, file.at); continue; }

      while (true) {

        const p = await piece(h.kind);

        /* One piece is called damaged, as if the line had been bad */
        if (!p.isGood || (file.at > 20000 && errors++ === 0)) { if (!p.isGood) throw new Error('Wrong CRC'); header(9, file.at); break; }

        file.parts.push(p.data);
        file.at += p.data.length;

        if (p.end === 0x6B || p.end === 0x6A) header(3, file.at);
        if (p.end === 0x68 || p.end === 0x6B) break;
      }
    }

    if (h.type === 11 && h.value === file.at) { files.push({ name: file.name, data: Buffer.concat(file.parts) }); header(1, 0x20 << 24); }
    if (h.type === 8) { header(8); await serial.bytes(2, 3000).catch(() => {}); return files; }
  }
}
