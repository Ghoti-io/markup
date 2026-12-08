// SPDX-License-Identifier: LGPL-3.0-only
//
// Copyright (C) 2026 Corey Pennycuff
//
// This file is part of Ghoti.io Markup.
//
// Ghoti.io Markup is free software: you can redistribute it and/or modify it
// under the terms of the GNU Lesser General Public License version 3 as
// published by the Free Software Foundation.
//
// Ghoti.io Markup is distributed in the hope that it will be useful, but
// WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY
// or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser General Public
// License for more details.
//
// You should have received a copy of the GNU Lesser General Public License
// along with this program.  If not, see <https://www.gnu.org/licenses/>.

// The browser driver of the counter text record (tools/oracle/css_counter_record.py): the text Chromium and Firefox generate for a counter value.
//
//   counter_driver.mjs chromium|firefox    read documents on standard input, write one answer a line
//
// One document is {"css": "...", "items": [[style, value, flow], ...]}: `css` the sheet's rules (@counter-style and the like), `style` the counter style as `counter()` takes it,
// `flow` declarations of the element. One answer is a JSON array of strings, the generated text of `counter()` for each item. The first line of the output is `#` and a JSON
// object that names the engine and the browser's version.
//
// The two engines give generated text by different doors. Chromium: the layout snapshot of the DevTools protocol, between two private use characters. Firefox: the computed label of
// a heading, whose name is its content, generated content included (Chromium's computed label leaves counter() out). The browser is driven as driver.mjs drives it, in the same image;
// the documents are data, nothing of them is run, and no network is read.

import { spawn } from 'node:child_process';
import { readFileSync } from 'node:fs';

const TIMEOUT_MS = 60000;

const ENGINES = {
  chromium: {
    driver: ['/opt/chromedriver/chromedriver', ['--port=9515', '--allowed-ips=127.0.0.1']],
    port: 9515,
    capabilities: {
      browserName: 'chrome',
      'goog:chromeOptions': {
        binary: '/opt/chrome/chrome',
        args: ['--headless=new', '--no-sandbox', '--disable-gpu', '--disable-dev-shm-usage', '--no-first-run', '--disable-extensions', '--disable-background-networking',
          '--disable-component-update', '--disable-sync', '--no-proxy-server', '--host-resolver-rules=MAP * ~NOTFOUND', '--mute-audio'],
      },
    },
  },
  firefox: {
    driver: ['/opt/geckodriver/geckodriver', ['--port=4444', '--host=127.0.0.1', '--binary=/opt/firefox/firefox']],
    port: 4444,
    capabilities: {
      browserName: 'firefox',
      'moz:firefoxOptions': {
        binary: '/opt/firefox/firefox',
        args: ['-headless'],
        prefs: {
          'app.update.auto': false,
          'app.update.enabled': false,
          'datareporting.policy.dataSubmissionEnabled': false,
          'browser.shell.checkDefaultBrowser': false,
          'network.proxy.type': 1,
          'network.proxy.http': '127.0.0.1',
          'network.proxy.http_port': 9,
          'network.proxy.ssl': '127.0.0.1',
          'network.proxy.ssl_port': 9,
        },
      },
    },
  },
};

function fail(message) {
  process.stderr.write(`counter-driver: ${message}\n`);
  process.exit(2);
}

const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

async function http(port, method, path, body) {
  const response = await fetch(`http://127.0.0.1:${port}${path}`, {
    method,
    headers: { 'content-type': 'application/json' },
    body: body === undefined ? undefined : JSON.stringify(body),
    signal: AbortSignal.timeout(TIMEOUT_MS),
  });
  const json = JSON.parse(await response.text());
  if (!response.ok) {
    throw new Error(`${method} ${path}: ${response.status} ${JSON.stringify(json).slice(0, 300)}`);
  }
  return json.value;
}

function page(doc, wrap) {
  const rules = doc.items.map((item, i) => `#i${i}{${item[2] || ''}}#i${i}::before{content:${wrap[0]}counter(c, ${item[0]})${wrap[1]}}`).join('\n');
  const elements = doc.items.map((item, i) => `<h1 id="i${i}" style="counter-reset: c ${item[1]}"></h1>`).join('');
  const html = `<!doctype html><meta charset=utf-8><style>h1{white-space:pre}\n${doc.css}\n${rules}</style>${elements}`;
  return 'data:text/html;charset=utf-8,' + encodeURIComponent(html);
}

async function answer(engine, port, session, doc) {
  // a no-break space beside each sentinel keeps the white space at the ends of the text from being trimmed
  const wrap = ['"\\e000" ', ' "\\e001"'];
  await http(port, 'POST', `${session}/url`, { url: page(doc, wrap) });
  let texts;
  if (engine === 'chromium') {
    const snapshot = await http(port, 'POST', `${session}/goog/cdp/execute`, { cmd: 'DOMSnapshot.captureSnapshot', params: { computedStyles: [] } });
    const layout = snapshot.documents[0].layout;
    texts = [layout.text.map((t) => (t < 0 ? '' : snapshot.strings[t])).join('')];
  } else {
    texts = [];
    for (let i = 0; i < doc.items.length; i++) {
      const element = await http(port, 'POST', `${session}/element`, { using: 'css selector', value: `#i${i}` });
      texts.push(await http(port, 'GET', `${session}/element/${Object.values(element)[0]}/computedlabel`));
    }
  }
  const out = [...texts.join('').matchAll(/\ue000([^\ue001]*)\ue001/g)].map((m) => m[1]);
  if (out.length !== doc.items.length) {
    fail(`${engine} gave ${out.length} texts for ${doc.items.length} items`);
  }
  return out;
}

async function main() {
  const engine = process.argv[2];
  const spec = ENGINES[engine];
  if (!spec) {
    fail('usage: counter_driver.mjs chromium|firefox');
  }
  const [binary, args] = spec.driver;
  const child = spawn(binary, args, { stdio: ['ignore', 'ignore', 'ignore'] });
  child.on('error', (e) => fail(`${binary}: ${e.message}`));
  let ready = false;
  for (let i = 0; i < 100 && !ready; i++) {
    try {
      await http(spec.port, 'GET', '/status');
      ready = true;
    } catch {
      await sleep(100);
    }
  }
  if (!ready) {
    fail(`${binary} did not answer on port ${spec.port}`);
  }
  const value = await http(spec.port, 'POST', '/session', { capabilities: { alwaysMatch: spec.capabilities } });
  const session = `/session/${value.sessionId}`;
  process.stdout.write(`#${JSON.stringify({ engine, version: value.capabilities.browserVersion })}\n`);
  for (const line of readFileSync(0, 'utf8').split('\n')) {
    if (line) {
      process.stdout.write(`${JSON.stringify(await answer(engine, spec.port, session, JSON.parse(line)))}\n`);
    }
  }
  try {
    await http(spec.port, 'DELETE', session);
  } catch { /* the browser is going away */ }
  child.kill('SIGKILL');
}

main().then(() => process.exit(0), (e) => fail(e.stack));
