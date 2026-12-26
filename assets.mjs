/*
 * Writes what the firmware contains and other parts of the project make: the clients, the cable protocol, the font of the
 * display and the logo. build.cmd runs it before it compiles. Where the firmware is alone, without the rest of the project,
 * there is nothing to do: the files it once wrote are part of the firmware.
 */
import { copyFileSync, existsSync, mkdirSync, readFileSync, statSync, writeFileSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

const here   = dirname(fileURLToPath(import.meta.url));
const source = join(here, '..', '..');
const sketch = join(here, 'RetroNet');
const client = join(source, 'client');
const note   = '/* Written by assets.mjs. Do not change it here. */\n#pragma once\n';

if (!existsSync(join(client, 'win', 'retronet.h'))) {

  console.log('The rest of PC RetroNET is not here. The clients stay as they are.');
  process.exit(0);
}

/* A text keeps the compiler several times faster than a list of numbers. */
const literal = bytes => {

  const lines = [];

  for (let i = 0; i < bytes.length; i += 64) {

    lines.push('"' + [...bytes.subarray(i, i + 64)].map(b => '\\' + b.toString(8).padStart(3, '0')).join('') + '"');
  }

  return lines.join('\n  ');
};

const files = [
  { id: 'WIN16', name: 'RETRO16.EXE', path: join(client, 'win', 'bin', 'retro16.exe') },
  { id: 'WIN32', name: 'RETRO32.EXE', path: join(client, 'win', 'bin', 'retro32.exe') },
  { id: 'DOS', name: 'RETRO.EXE', path: join(client, 'dos', 'bin', 'retro.exe') },
  { id: 'BATCH', name: 'RETRONET.BAT', path: join(source, 'tools', 'tryit', 'disk', 'RETRONET.BAT') }
];

const version = readFileSync(join(client, 'win', 'retronet.h'), 'latin1').match(/#define VERSION\s+"([^"]+)"/)[1];

let text = `${note}#include <stdint.h>\n\n#define CLIENT_VERSION "${version}"\n\nstruct ClientFile {\n\n  const char    *name;\n  const uint8_t *data;\n  uint32_t       size;\n};\n\n`;

text += files.map(f => `extern const ClientFile CLIENT_${f.id};`).join('\n');
text += '\nextern const ClientFile *const CLIENT_FILES[4];\n';
writeFileSync(join(sketch, 'clients.h'), text);

text = '/* Written by assets.mjs. Do not change it here. */\n#include "clients.h"\n\n';

for (const file of files) {

  const bytes = readFileSync(file.path);

  text += `static const char DATA_${file.id}[] =\n  ${literal(bytes)};\n\n`;
  text += `const ClientFile CLIENT_${file.id} = { "${file.name}", (const uint8_t *)DATA_${file.id}, ${bytes.length} };\n\n`;
  console.log(`${file.name}  ${bytes.length} bytes, ${statSync(file.path).mtime.toISOString().slice(0, 16)}`);
}

text += `const ClientFile *const CLIENT_FILES[4] = { ${files.map(f => '&CLIENT_' + f.id).join(', ')} };\n`;
writeFileSync(join(sketch, 'clients.cpp'), text);

/* The printable part of ASCII, 8 by 16 points, from the font of the clients */
const shapes = new Map(readFileSync(join(client, 'art', 'unscii-16.hex'), 'latin1').split(/\r?\n/).filter(l => l.includes(':')).map(l => [parseInt(l.split(':')[0], 16), l.split(':')[1]]));
const font   = [];

for (let code = 0x20; code < 0x7F; code++) {

  font.push('  { ' + shapes.get(code).slice(0, 32).match(/../g).map(b => '0x' + b).join(', ') + ' }');
}

const logo = readFileSync(join(source, 'RetroNet.Server', 'Assets', 'logo.gif'));

writeFileSync(join(sketch, 'assets.h'), `${note}#include <stdint.h>\n\nstatic const uint8_t FONT[95][16] = {\n${font.join(',\n')}\n};\n\nstatic const uint8_t LOGO[${logo.length}] = { ${[...logo].join(', ')} };\n`);

for (const name of ['cable.c', 'cable.h']) {

  copyFileSync(join(client, 'win', name), join(sketch, name));
}

mkdirSync(join(here, 'docs'), { recursive: true });
copyFileSync(join(source, '..', 'docs', 'PROTOCOL.md'), join(here, 'docs', 'PROTOCOL.md'));

console.log(`Clients of version ${version}`);
