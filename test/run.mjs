/*
 * node run.mjs <qemu-system-xtensa> <merged image of the test build> <empty folder> <part>
 * Parts: lists, web, cable, terminal, busy. They do not depend on each other and may run at the same time.
 */
import { mkdirSync, readFileSync } from 'node:fs';
import { createHash } from 'node:crypto';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { Cable, Report, boot, dial, get, wait } from './lib.mjs';

const [qemu, image, root, part] = process.argv.slice(2);
const names  = ['lists', 'web', 'cable', 'terminal', 'busy'];
const folder = join(root, part);
const report = new Report(), check = report.check.bind(report);
const sketch = join(dirname(fileURLToPath(import.meta.url)), '..', 'RetroNet');
const same   = (a, b) => createHash('sha1').update(a).digest('hex') === createHash('sha1').update(b).digest('hex');

/* The clients, out of the source file that brings them into the firmware */
const clients = Object.fromEntries([...readFileSync(join(sketch, 'clients.cpp'), 'latin1').matchAll(/DATA_(\w+)\[\] =\s*([^;]+);[^{]+\{ "([^"]+)"/g)]
  .map(m => [m[3], Buffer.from([...m[2].matchAll(/\\(\d{3})/g)].map(b => parseInt(b[1], 8)))]));

mkdirSync(folder, { recursive: true });

const started = Date.now();
const machine = await boot({ qemu, image, folder, base: 21000 + names.indexOf(part) * 10,
  settings: { name: part === 'busy' ? 'Our <Server>' : '', code: part === 'busy' ? 'secret 1' : '', speed: part === 'terminal' ? 115200 : 57600, largest: 100 } });

check(machine.setup.includes('In reach: First, Second') && machine.saved.includes('Saved'), 'first start with the setup', machine.setup + machine.saved);
check(machine.log().includes('Address '), `starts (${Date.now() - started} ms)`, machine.log() + machine.errors());

/* Waits until a download is ready */
async function ready(line, job) {

  let state;

  for (let i = 0; i < 100; i++) {

    state = (await line.ask(`STAT ${job}`)).first;

    if (!state.startsWith('200 BUSY'))
      break;

    await wait(700);
  }

  return state;
}

/* Finds a title, and fetches the first small ZIP file of it */
async function fetchTitle(line, words, most = 2000000) {

  const found = await line.ask(`FIND 1 ${words}`);

  for (const row of (found.lines ?? []).slice(1, 8)) {

    const id    = row.split('\t')[0];
    const files = await line.ask(`SRCS ${id}`);
    const file  = (files.lines ?? []).map(l => l.split('\t')).find(f => f[1] === '1' && +f[2] > 0 && +f[2] < most && /\.zip$/i.test(f[3]));

    if (file) return { id, file, title: row.split('\t')[1] };
  }

  throw new Error(`No small ZIP file for ${words}: ${JSON.stringify(found)}`);
}

const parts = {

  /* Everything the client asks, over the network */
  async lists() {

    const line = await dial(machine.ports.client);
    let a = await line.ask('HELLO 2026.12.24.02 Win32 640x480');

    check(a.first === '200 PC RetroNET', 'HELLO', a.first);
    a = await line.ask('STATS');
    check(+a.first.slice(4).split('\t')[0] > 50000, 'STATS', a.first);
    a = await line.ask('MOTD');
    check(a.lines?.length > 0 && !a.lines.join(' ').includes('out of date'), 'MOTD', JSON.stringify(a));
    a = await line.ask('CATS');
    check(a.lines?.length === 14, 'CATS', JSON.stringify(a));
    a = await line.ask('CATS textfiles:');
    check(a.lines?.length > 20 && a.lines[0].split('\t').length === 4, `CATS textfiles: ${a.lines?.length} sections`, JSON.stringify(a).slice(0, 300));

    const node = a.lines?.[0].split('\t')[0];

    a = await line.ask(`CATS ${node}`);
    check(a.first.startsWith('210'), `CATS ${node}`, a.first);
    a = await line.ask(`LIST 1 ${node}`);
    check(a.lines?.length >= 1, `LIST in a disc: ${a.lines?.length}`, JSON.stringify(a).slice(0, 300));
    a = await line.ask('LIST 1/title/MS-DOS/m *:games');
    check(a.lines?.length === 26 && a.lines[0].startsWith('1\t') && /^\d+\tM/i.test(a.lines[1]), 'LIST games from M', JSON.stringify(a).slice(0, 300));
    a = await line.ask('WARP');
    check(a.lines?.length > 10, 'WARP', JSON.stringify(a).slice(0, 300));
    a = await line.ask('FIND 1 vesa driver');
    check(a.lines?.length > 3, 'FIND', JSON.stringify(a).slice(0, 300));
    a = await line.ask('FIND 1 tetrisp');

    const own = a.lines?.slice(1).find(l => +l.split('\t')[0] >= 0x40000000);

    check(own, 'FIND shows single files of discs', JSON.stringify(a).slice(0, 300));

    if (own) {

      a = await line.ask(`INFO ${own.split('\t')[0]}`);
      check(a.lines?.[0].startsWith('Title: '), 'INFO of a single file', JSON.stringify(a).slice(0, 300));
    }

    const title = await fetchTitle(line, 'keen');

    a = await line.ask(`INFO ${title.id}`);
    check(a.lines?.includes('') && a.lines.some(l => l.startsWith('Source: ')), `INFO ${title.title}`, JSON.stringify(a).slice(0, 300));
    a = await line.ask(`PREP ${title.id} ${title.file[0]}`);

    const job = a.first.slice(4), state = await ready(line, job);

    check(state.startsWith('200 READY'), `PREP and STAT: ${state}`, state);
    a = await line.ask(`FILES ${job}`);

    const files = (a.lines ?? []).map(l => l.split('\t'));

    check(files.length > 1 && files.every(f => /^[^:]+$/.test(f[2]) && f[2].split('\\').every(n => /^[^.]{1,8}(\.[^.]{1,3})?$/.test(n))), `FILES: ${files.length}`, JSON.stringify(a).slice(0, 300));

    const zip = (await line.ask(`GET ${job} 0 0`)).body;

    check(zip?.length === +title.file[2], `GET of the original, ${zip?.length} bytes`, title.file[2]);

    /* The directory at the end of the ZIP file says what every file must be */
    const { inflateRawSync, crc32 } = await import('node:zlib');
    const wanted = new Map();
    let at = zip.readUInt32LE(zip.lastIndexOf('PK\x05\x06', undefined, 'latin1') + 16);

    while (zip.readUInt32LE(at) === 0x02014B50) {

      const size = zip.readUInt32LE(at + 24), n = zip.readUInt16LE(at + 28);

      if (!zip.toString('latin1', at + 46, at + 46 + n).endsWith('/')) wanted.set(`${size}/${zip.readUInt32LE(at + 16)}`, true);

      at += 46 + n + zip.readUInt16LE(at + 30) + zip.readUInt16LE(at + 32);
    }

    let isGood = true;

    for (const file of files.slice(1, 40)) {

      const body = (await line.ask(`GET ${job} ${file[0]} 0`)).body;

      isGood &&= body.length === +file[1] && wanted.has(`${body.length}/${crc32(body)}`);
    }

    check(isGood && inflateRawSync, 'every unpacked file has the checksum of the archive');

    const whole = (await line.ask(`GET ${job} 1 0`)).body, rest = (await line.ask(`GET ${job} 1 100`)).body;

    check(same(whole.subarray(100), rest), 'GET continues in the middle');
    a = await line.ask(`LOOK ${job} 1`);
    check(a.lines?.length > 1 && /^[01]\t\d+\t/.test(a.lines[0]), 'LOOK', JSON.stringify(a).slice(0, 300));

    for (const kind of ['T', 'B']) {

      const row = a.lines?.find(l => l.startsWith(kind + '\t'));

      if (!row) continue;

      const text = await line.ask(`READ ${job} 1 ${row.split('\t')[1]}`);

      check(text.lines?.[0].split('\t')[1] === kind && text.lines.length > 1 && text.lines.slice(1).every(l => l.length <= 80), `READ of kind ${kind}`, JSON.stringify(text).slice(0, 300));
    }

    a = await line.ask(`FOLD ${node}`);
    check(a.first.startsWith('500'), 'FOLD is refused politely', a.first);
    a = await line.ask('SAVE \\X GET 1 1 0');
    check(a.first.startsWith('403'), 'SAVE is refused', a.first);
    a = await line.ask('LOOK 1 1 ../../x');
    check(a.first.startsWith('500'), 'a strange place is refused', a.first);
    a = await line.ask('INFO 999999999');
    check(a.first.startsWith('500'), 'INFO of nothing', a.first);
    a = await line.ask('XYZZY');
    check(a.first.startsWith('502'), 'unknown command', a.first);
    a = await line.ask('QUIT');
    check(a.first === '200 Goodbye', 'QUIT', a.first);
  },

  /* Pages, pictures, and the clients for browsers */
  async web() {

    const port = machine.ports.web;
    let a = await get(port, '/');

    check(a.status === 200 && a.body.includes('Device Drivers') && !a.body.includes(0x80), 'main menu', a.body.toString('latin1').slice(0, 200));

    for (const name of ['RETRO16.EXE', 'RETRO32.EXE', 'RETRO.EXE']) {

      a = await get(port, `/client/${name}`);
      check(same(a.body, clients[name]), `/client/${name}`, a.body.length);
    }

    a = await get(port, '/logo.gif');
    check(a.body.toString('latin1', 0, 3) === 'GIF', 'logo');

    for (const path of ['/search?q=keen', '/search?cat=drivers&sort=random', '/sources', '/browse?src=archive', '/browse?src=dosgames', '/client', '/help', '/ready']) {

      a = await get(port, path);
      check(a.status === 200 && a.body.includes('</HTML>'), path, a.status);
    }

    /* Longer than the memory of a page. All of it has to arrive, and in order. */
    a = await get(port, '/browse?src=textfiles');

    let page = a.body.toString('latin1');

    check((page.match(/<A HREF="\/browse\?src=textfiles/g) ?? []).length === 300 && page.includes('more sections are not shown') && page.trimEnd().endsWith('</BODY></HTML>'), `a page of ${page.length} bytes`, page.slice(-200));

    /* A title, its download, and what is inside, the way somebody clicks through it */
    page = (await get(port, '/search?q=keen+dreams')).body.toString('latin1');

    const item = page.match(/item\?id=(\d+)"><B>Commander Keen - Keen Dreams</)?.[1];

    page = (await get(port, `/item?id=${item}`)).body.toString('latin1');
    check(page.includes('Id Software') && page.includes('VALUE="Get"') && page.indexOf('<TH ALIGN=LEFT>File') < page.indexOf('id Software, Inc.') && page.includes('Screenshot'), 'page of a title', page.slice(0, 1500));

    a = await get(port, '/get', { method: 'POST', body: new URLSearchParams({ id: item, f: 0 }) });
    page = a.body.toString('latin1');

    const job = page.match(/job\?id=(\d+)/)?.[1];

    for (let i = 0; i < 40 && page.includes('Check again'); i++) {

      await wait(1000);
      page = (await get(port, `/job?id=${job}`)).body.toString('latin1');
    }

    check(page.includes('8 extracted files') && page.includes('KDREAMS.EXE'), 'page of a download', page.slice(-900));

    const program = page.match(/\/file\/\d+\/\d+\/KDREAMS\.EXE/i)?.[0];

    a = await get(port, program ?? '/');
    check(a.body.toString('latin1', 0, 2) === 'MZ', `a file out of it: ${a.body.length} bytes`);
    page = (await get(port, `/look?id=${job}`)).body.toString('latin1');
    check(page.includes('look?id=') && page.trimEnd().endsWith('</HTML>'), 'look inside', page.slice(-900));

    a = await get(port, '/nothing');
    check(a.status === 404, 'unknown page', a.status);

    /* Pictures in the three formats */
    const line = await dial(machine.ports.client);
    let kinds = 0;

    await line.ask('HELLO 2026.12.24.02 Win32 640x480');

    for (const [words, note] of [['LIST 1/title//c *:games', 'a game'], ['LIST 1 *:magazines', 'a magazine']]) {

      const rows = (await line.ask(words)).lines?.slice(1) ?? [];

      for (const row of rows.slice(0, 6)) {

        const id = row.split('\t')[0], info = await line.ask(`INFO ${id}`), count = +(info.lines?.find(l => l.startsWith('Pictures: ')) ?? ': 0').split(': ')[1];

        if (count === 0) continue;

        const bmp = await line.ask(`IMG ${id} 0 320 200 256`, 90000);

        if (!check(bmp.body?.toString('latin1', 0, 2) === 'BM' && bmp.body.readUInt32LE(2) === bmp.body.length && bmp.body.readUInt32LE(18) <= 320 && bmp.body.readUInt32LE(22) <= 200,
          `IMG of ${note}: ${bmp.body?.readUInt32LE(18)} x ${bmp.body?.readUInt32LE(22)}`, bmp.first)) continue;

        const { writeFileSync } = await import('node:fs');

        writeFileSync(join(folder, `picture${kinds}.bmp`), bmp.body);

        for (const colours of [16, 2]) {

          const small = await line.ask(`IMG ${id} 0 160 100 ${colours}`);

          check(small.body?.readUInt16LE(28) === (colours === 16 ? 4 : 1) && small.body.length === small.body.readUInt32LE(2), `IMG with ${colours} colours`, small.first);
          writeFileSync(join(folder, `picture${kinds}-${colours}.bmp`), small.body);
        }

        const gif = await get(port, `/img.gif?id=${id}&n=0&w=200&h=150`);

        check(gif.body.toString('latin1', 0, 6) === 'GIF87a' && gif.body.at(-1) === 0x3B, 'the same as GIF', gif.status);
        writeFileSync(join(folder, `picture${kinds++}.gif`), gif.body);
        break;
      }
    }

    check(kinds === 2, 'pictures were found', kinds);
  },

  /* The client on the cable: two calls at once, with bytes that get lost */
  async cable() {

    const serial = await dial(machine.ports.serial), cable = new Cable(serial, 0.0003);

    serial.feed = d => cable.feed(d);

    const control = cable.open(0).line, transfer = cable.open(1).line;
    let a = await control.ask('HELLO 2026.12.24.02 Win16 640x480');

    check(a.first === '200 PC RetroNET', 'HELLO on the first line', a.first);
    a = await transfer.ask('HELLO 2026.12.24.02 Win16 640x480');
    check(a.first === '200 PC RetroNET', 'HELLO on the second line', a.first);

    const title = await fetchTitle(control, 'commander keen', 700000);
    const job   = (await transfer.ask(`PREP ${title.id} ${title.file[0]}`)).first.slice(4), state = await ready(transfer, job);

    check(state.startsWith('200 READY'), state, state);

    /* Browsing goes on during the transfer */
    const body = transfer.ask(`GET ${job} 0 0`, 200000);
    let lists = 0;

    for (let i = 0; i < 4; i++) {

      a = await control.ask(`LIST ${i + 1} *:games`);
      lists += a.lines?.length === 26;
    }

    check(lists === 4, 'four lists during a transfer', lists);

    const zip = (await body).body, net = await dial(machine.ports.client);

    await net.ask('HELLO x');
    check(same(zip, (await net.ask(`GET ${job} 0 0`)).body), `the file is the same as over the network, ${zip.length} bytes, ${cable.lost} bytes lost on the way`);
    cable.hangUp(cable.calls[1]);
    await wait(500);
    a = await cable.open(1).line.ask('HELLO again');
    check(a.first === '200 PC RetroNET', 'a second call after hanging up', a.first);
    a = await control.ask('QUIT');
    check(a.first === '200 Goodbye', 'QUIT', a.first);
    cable.stop();
  },

  /* A terminal program on the cable */
  async terminal() {

    const serial = await dial(machine.ports.serial);
    const { receive } = await import('./receivers.mjs');

    for (const [system, way, name] of [['1', 'X', 'RETRO16.EXE'], ['2', 'Z', 'RETRO32.EXE'], ['3', 'Z', 'RETRO.EXE'], ['3', 'Y', 'RETRO.EXE'], ['2', 'K', 'RETRO32.EXE']]) {

      if (serial.data.length === 0) serial.write('\r');

      const menu = await serial.until('Your choice: ');

      check(menu.includes('Windows 3.1') && menu.includes('RETRO.EXE'), 'ENTER brings the menu', menu);
      serial.write(system);
      await serial.until('Your choice: ');
      serial.write(way);
      await serial.until('binary file now.\r\n');

      if (way === 'X' || way === 'K') await serial.until('Save it as');
      if (way === 'X' || way === 'K') await serial.until('\r\n');

      const files = await receive(way, serial), wanted = clients[name];
      const got   = files[0]?.data ?? Buffer.alloc(0);

      check(same(way === 'X' || way === 'K' ? got.subarray(0, wanted.length) : got, wanted) && got.length - wanted.length < 1024, `${name} by ${way}: ${got.length} bytes`, `${wanted.length} wanted`);

      if (system === '3') check(files[1]?.name === 'RETRONET.BAT' && files[1].data.includes('GO.BAT'), 'RETRONET.BAT comes along', files.length);

      const words = await serial.until('Which system', 20000);

      check(words.includes('Enter COM1'), 'and says what to enter', words);
    }

    /* The program that was just fetched calls while the menu is still there */
    await serial.until('Your choice: ');

    const cable = new Cable(serial);

    serial.feed = d => cable.feed(d);

    const a = await cable.open(0).line.ask('HELLO 2026.12.24.02 Win32 640x480', 8000);

    check(a.first === '200 PC RetroNET', 'the client takes over from the menu', a.first);
    cable.stop();
  },

  /* An access code, and more callers than there is memory for */
  async busy() {

    const a = await dial(machine.ports.client), b = await dial(machine.ports.client);
    const door = await a.ask('HELLO x'), closed = await a.ask('STATS'), wrong = await a.ask('PASS secret'), right = await a.ask('PASS secret 1');

    check(door.first === '401 Our <Server>' && closed.first.startsWith('401') && wrong.first.startsWith('401') && right.first === '200 Welcome', 'access code of the client', [door, closed, wrong, right].map(r => r.first));
    await b.ask('PASS secret 1');

    const page = await get(machine.ports.web, '/ready'), entry = await get(machine.ports.web, '/signon', { method: 'POST', body: new URLSearchParams({ code: 'secret 1' }) });
    const headers = { cookie: (entry.headers.get('set-cookie') ?? '').split(';')[0] };

    check(page.body.includes('TYPE=PASSWORD') && page.body.includes('Our &lt;Server&gt;') && entry.status === 302, 'access code of the pages', entry.status);
    const answers = await Promise.all([a.ask('FIND 1 doom'), b.ask('CATS simtel:')]);

    check(answers[0].lines?.length > 3 && answers[1].lines?.length >= 3, 'two callers at once', JSON.stringify(answers).slice(0, 300));

    /* Somebody looks at pictures and lists while a download is unpacked */
    const found = await a.ask('FIND 1 keen'), titles = (found.lines ?? []).slice(1).map(l => l.split('\t'));
    const game = titles.find(t => t[1] === 'Commander Keen - Keen Dreams') ?? titles[1], files = await a.ask(`SRCS ${game[0]}`);
    const job = (await a.ask(`PREP ${game[0]} ${files.lines.find(l => /\.zip$/i.test(l)).split('\t')[0]}`)).first.slice(4);
    const pictures = [];
    let state = '';

    for (let i = 0; i < 40 && (state.startsWith('200 BUSY') || i < 3); i++) {

      const [picture, answer] = await Promise.all([b.ask(`IMG ${titles[i % 6][0]} 0 ${280 + i} 176 256`), a.ask(`STAT ${job}`)]);

      pictures.push(picture.first.slice(0, 3));
      state = answer.first;
    }

    check(/\d files ready$/.test(state) && !state.includes('damaged'), `unpacked beside ${pictures.length} pictures (${pictures}): ${state}`, state);

    const many = await Promise.all(Array.from({ length: 5 }, (_, i) => wait(i * 150).then(() => get(machine.ports.web, i % 2 ? '/search?q=windows' : '/browse?src=vogons', { headers })).then(r => r.status, e => e.cause?.code ?? e.message)));

    check(many.every(s => s === 200 || s === 503), `five browsers at once: ${many}`, many);
    await wait(500);

    const calm = await get(machine.ports.web, '/search?q=mouse', { headers });

    check(calm.status === 200 && calm.body.includes('item?id='), 'and everything works afterwards', calm.status);
  }
};

try {

  await parts[part]();
} catch (error) {

  check(false, error.message, error.stack);
}

const log = machine.log();

/* It has started twice: at the beginning, and by itself after the setup */
check(!/Guru|abort\(\)|Backtrace/.test(log) && log.match(/rst:0x/g).length === 2, 'no crash', log.slice(-1500));
check(!log.includes('Memory allocation failed'), `memory: ${Math.min(...[...log.matchAll(/(\d+) at least/g)].map(m => +m[1]))} bytes were always left`, log.slice(-1500));
check(machine.child.exitCode === null, 'still running', machine.errors());
machine.stop();
console.log(`${part}: ${report.good} good, ${report.bad} bad, ${Math.round((Date.now() - started) / 1000)} s`);
process.exit(report.bad ? 1 : 0);
