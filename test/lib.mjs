/*
 * Helpers for the tests: the firmware in QEMU, a client on the network, a client on the cable, and terminal programs.
 */
import { spawn } from 'node:child_process';
import { closeSync, copyFileSync, ftruncateSync, openSync, readFileSync, writeFileSync } from 'node:fs';
import { connect } from 'node:net';
import { join } from 'node:path';

export const wait = ms => new Promise(r => setTimeout(r, ms));

/* Starts the firmware. Every test has ports, a card and a flash of its own, so several can run side by side. */
export async function boot({ qemu, image, folder, base, settings = {} }) {

  const flash = join(folder, 'flash.bin'), card = join(folder, 'card.img'), log = join(folder, 'uart0.log');

  copyFileSync(image, flash);

  const file = openSync(card, 'w');

  ftruncateSync(file, 1024 ** 3);
  closeSync(file);
  writeFileSync(log, '');

  const ports  = { client: base, web: base + 1, serial: base + 2, setup: base + 3 };
  const output = [];
  const child  = spawn(qemu, ['-M', 'esp32', '-nographic', '-m', '4M', '-drive', `file=${flash},if=mtd,format=raw`, '-drive', `file=${card},if=sd,format=raw`,
    '-nic', `user,model=open_eth,hostfwd=tcp:127.0.0.1:${ports.client}-:1993,hostfwd=tcp:127.0.0.1:${ports.web}-:8086,hostfwd=tcp:127.0.0.1:${ports.setup}-:80`,
    '-serial', `file:${log}`, '-serial', 'null', '-serial', `tcp:127.0.0.1:${ports.serial},server=on,wait=off`, '-monitor', 'none'], { stdio: ['ignore', 'pipe', 'pipe'] });

  child.stderr.on('data', d => output.push(d.toString()));

  const machine = { ports, child, log: () => readFileSync(log, 'latin1'), errors: () => output.join(''), stop: () => child.kill() };

  const says = async text => {

    for (let i = 0; i < 240 && !machine.log().includes(text) && child.exitCode === null; i++) await wait(250);
  };

  /* A new server knows no network, so it begins with the setup, and starts again with what was entered */
  await says('Setup on ');
  machine.setup = await get(ports.setup, '/').then(a => a.body.toString('latin1'), e => e.message);
  machine.saved = await get(ports.setup, '/', { method: 'POST', body: new URLSearchParams({ network: 'First', password: 'a+b c&d', ...settings }) }).then(a => a.body.toString('latin1'), e => e.message);
  await says('Address ');

  return machine;
}

/* A connection whose bytes can be waited for */
export class Line {

  data = Buffer.alloc(0);
  isClosed = false;
  #wake = () => {};

  constructor(write) { this.write = write; }

  feed(bytes) { this.data = Buffer.concat([this.data, bytes]); this.#wake(); }
  close() { this.isClosed = true; this.#wake(); }

  async #more(until) {

    const left = until - Date.now();

    if (left <= 0) throw new Error(`Nothing more came. Last: ${JSON.stringify(this.data.toString('latin1').slice(-120))}`);
    if (this.isClosed) throw new Error('The line was closed.');

    await new Promise(r => { const t = setTimeout(r, left); this.#wake = () => { clearTimeout(t); r(); }; });
  }

  async bytes(count, patience = 60000) {

    const until = Date.now() + patience;

    while (this.data.length < count) await this.#more(until);

    const part = this.data.subarray(0, count);

    this.data = this.data.subarray(count);

    return part;
  }

  async line(patience = 60000) {

    const until = Date.now() + patience;

    while (!this.data.includes(10)) await this.#more(until);

    return (await this.bytes(this.data.indexOf(10) + 1)).toString('latin1').replace(/\r?\n$/, '');
  }

  async until(text, patience = 20000) {

    const until = Date.now() + patience;

    while (!this.data.includes(text, 0, 'latin1')) await this.#more(until);

    return (await this.bytes(this.data.indexOf(text, 0, 'latin1') + text.length)).toString('latin1');
  }

  /* The three forms of an answer */
  async ask(command, patience = 60000) {

    this.write(command + '\r\n');

    const first = await this.line(patience);

    if (first.startsWith('250 ')) return { first, body: Buffer.from(await this.bytes(+first.slice(4), patience)) };
    if (!first.startsWith('210')) return { first };

    const lines = [];

    for (let l = await this.line(patience); l !== '.'; l = await this.line(patience)) lines.push(l.startsWith('.') ? l.slice(1) : l);

    return { first, lines };
  }
}

export const dial = port => new Promise((good, bad) => {

  const socket = connect(port, '127.0.0.1');
  const line   = new Line(d => socket.write(d, 'latin1'));

  socket.setNoDelay(true);
  socket.on('data', d => line.feed(d));
  socket.on('close', () => line.close());
  socket.on('error', bad);
  socket.on('connect', () => good(line));
  line.end = () => socket.destroy();
});

export const get = async (port, path, options = {}) => {

  const answer = await fetch(`http://127.0.0.1:${port}${path}`, { redirect: 'manual', signal: AbortSignal.timeout(options.patience ?? 90000), ...options });

  return { status: answer.status, headers: answer.headers, body: Buffer.from(await answer.arrayBuffer()) };
};

/* ---------------------------------------------------------------- the cable, written again from its description */

const crc = data => {

  let sum = 0xFFFF;

  for (const b of data) { sum ^= b; for (let i = 0; i < 8; i++) sum = sum & 1 ? sum >> 1 ^ 0x8408 : sum >> 1; }

  return sum ^ 0xFFFF;
};

export class Cable {

  calls = [];
  stray = Buffer.alloc(0);
  lost = 0; seen = 0;
  #frame = null; #escaped = false;

  constructor(serial, loss = 0) { this.serial = serial; this.loss = loss; this.timer = setInterval(() => this.#tick(), 40); }

  stop() { clearInterval(this.timer); }

  open(index) {

    const call = { index, id: Math.floor(Math.random() * 255) + 1, isUp: false, expected: 0, base: 0, next: 0, waiting: [], limit: 0, got: 0, read: 0, movedAt: Date.now(), isDue: false };

    call.line = new Line(d => { const b = Buffer.from(d, 'latin1'); for (let i = 0; i < b.length; i += 128) call.waiting.push(b.subarray(i, i + 128)); this.#pump(call); });
    this.calls[index] = call;
    this.#send(call, 1);

    return call;
  }

  hangUp(call) { this.#send(call, 8); this.calls[call.index] = undefined; }

  #send(call, kind, number = 0, data = Buffer.alloc(0)) {

    const head = Buffer.concat([Buffer.from([kind << 4 | call.index, call.id, number, call.expected, call.expected + 32 & 255]), data]);
    const sum  = crc(head), all = [...head, sum & 255, sum >> 8], wire = [0x7E];

    for (const b of all) if (b === 0x7E || b === 0x7D || b === 0x11 || b === 0x13) wire.push(0x7D, b ^ 0x20); else wire.push(b);

    wire.push(0x7E);
    call.isDue = false;
    this.serial.write(Buffer.from(wire).toString('latin1'));
  }

  #pump(call) {

    while (call.isUp && call.next - call.base < call.waiting.length && (call.limit - call.next & 255) - 1 < 128 && (call.limit - call.next & 255) > 0) {

      this.#send(call, 3, call.next & 255, call.waiting[call.next - call.base]);
      call.next++;
      call.movedAt = Date.now();
    }
  }

  #tick() {

    for (const call of this.calls) {

      if (!call) continue;
      if (!call.isUp && Date.now() - call.movedAt > 500) { call.movedAt = Date.now(); this.#send(call, 1); }
      if (call.isUp && call.waiting.length && Date.now() - call.movedAt > 1500) { call.next = call.base; call.movedAt = Date.now(); this.#pump(call); }
      if (call.isDue) this.#send(call, 5);
    }
  }

  feed(bytes) {

    for (let b of bytes) {

      if (this.loss && Math.random() < this.loss) { this.lost++; continue; }

      if (b === 0x7E) {

        if (this.#frame?.length >= 7) { const f = Buffer.from(this.#frame); if (crc(f.subarray(0, -2)) === f.readUInt16LE(f.length - 2)) { this.seen++; this.#frame = null; this.#take(f.subarray(0, -2)); continue; } }
        this.#frame = []; this.#escaped = false; continue;
      }

      if (!this.#frame) { this.stray = Buffer.concat([this.stray, Buffer.from([b])]); continue; }
      if (b === 0x7D) { this.#escaped = true; continue; }
      this.#frame.push(this.#escaped ? b ^ 0x20 : b); this.#escaped = false;
    }
  }

  #take(f) {

    const call = this.calls[f[0] & 15], kind = f[0] >> 4;

    if (!call || f[1] !== call.id) return;
    if (kind === 2) { call.isUp = true; call.limit = f[4]; this.#pump(call); return; }
    if (kind === 8) { call.line.close(); return; }

    const moved = (f[3] - call.base) & 255;

    if (moved <= call.next - call.base) { call.waiting.splice(0, moved); call.base += moved; }

    call.limit = f[4];

    if (kind === 7) call.next = call.base;

    if (kind === 3 || kind === 4) {

      call.isDue = true;

      if (f[2] === call.expected) { call.isLost = false; call.expected = call.expected + 1 & 255; if (kind === 3) call.line.feed(Buffer.from(f.subarray(5))); else { this.#send(call, 5); call.line.close(); } }
      else if ((f[2] - call.expected & 255) < 128 && !call.isLost) { call.isLost = true; this.#send(call, 7); setTimeout(() => call.isLost = false, 300); }
    }

    if (kind === 6) call.isDue = true;
    this.#pump(call);
  }
}

/* Counts what holds and what does not */
export class Report {

  bad = 0; good = 0;

  check(isGood, text, detail = '') {

    if (isGood) this.good++; else this.bad++;
    console.log(`${isGood ? 'ok  ' : 'FAIL'} ${text}${isGood && !process.env.VERBOSE ? '' : '  ' + String(detail).slice(0, 400)}`);

    return isGood;
  }
}
