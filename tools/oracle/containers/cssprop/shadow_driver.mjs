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

// The browser driver of the shadow tree differential (tools/oracle/shadow_diff.py).
//
//   shadow_driver.mjs chromium|firefox     read documents on standard input (a JSON string a line), write one answer a line
//
// Each document is loaded as a page of its own (a data: URL, so the browser's own parser reads it with declarative shadow roots) and dumped by the
// function below, a constant of this file, to the lines shadow_ours.c writes: the tree with its shadow roots and template contents, each slot's
// assigned and flattened nodes, the flat tree, and a few computed values of every element with an id. A closed shadow root is reached only on a
// custom element (name `x-...`), through its element internals, which is why the generator makes closed roots on those alone. The first line of the
// output is `#` and a JSON object naming the engine and the image. The session is the one style_driver.mjs starts (same image and pins).

import { createInterface } from 'node:readline';
import { createRequire } from 'node:module';
import { spawn } from 'node:child_process';
import { readFileSync } from 'node:fs';

const require = createRequire('/opt/cssprop/package.json');
const WebSocket = require('ws');
const TIMEOUT_MS = 60000;

const DUMP = `() => {
  const internals = new Map();
  for (const name of ['x-a', 'x-b', 'x-c']) {
    customElements.define(name, class extends HTMLElement {
      constructor() {
        super();
        internals.set(this, this.attachInternals().shadowRoot);
      }
    });
  }
  const rootOf = (e) => e.shadowRoot || internals.get(e) || null;
  const isHtml = (e, name) => e.namespaceURI === 'http://www.w3.org/1999/xhtml' && e.localName === name;
  const one = (s) => s.replace(/[\\n\\r\\t]/g, ' ');
  const label = (n) => n.nodeType === 3 ? '"' + one(n.data) + '"' : '#' + one(n.id || n.localName);
  const kids = (n) => Array.from(n.childNodes).filter((c) => c.nodeType === 1 || c.nodeType === 3);
  const out = [];
  const elements = [];
  const slots = [];
  const tree = (n, depth, styled, shadowed) => {
    const pad = '.'.repeat(depth);
    if (n.nodeType === 3) {
      out.push(pad + '"' + one(n.data) + '"');
      return;
    }
    const attrs = Array.from(n.attributes).map((a) => one(a.name + '=' + a.value)).sort();
    out.push(pad + '<' + n.localName + (attrs.length ? ' ' + attrs.join(' ') : '') + '>');
    if (styled && n.id) elements.push(n);
    if (shadowed && isHtml(n, 'slot')) slots.push(n);
    if (isHtml(n, 'style')) return;
    const root = rootOf(n);
    if (root) {
      out.push(pad + '.#shadow ' + root.mode + ' delegates=' + +!!root.delegatesFocus + ' clonable=' + +!!root.clonable + ' serializable=' + +!!root.serializable);
      for (const c of kids(root)) tree(c, depth + 2, styled, true);
    }
    if (isHtml(n, 'template')) {
      out.push(pad + '.#content');
      for (const c of kids(n.content)) tree(c, depth + 2, false, false);
    }
    for (const c of kids(n)) tree(c, depth + 1, styled, shadowed);
  };
  tree(document.body, 0, true, false);
  out.push('--- slots');
  for (const s of slots) {
    const list = (o) => s.assignedNodes(o).map(label).join(',');
    out.push(label(s) + ' assigned=' + list() + ' flattened=' + list({ flatten: true }));
  }
  out.push('--- flat');
  const inShadow = (n) => n.getRootNode() instanceof ShadowRoot;
  const flat = (n, depth) => {
    out.push('.'.repeat(depth) + label(n));
    if (n.nodeType === 3 || isHtml(n, 'style')) return;
    const root = rootOf(n);
    let children = kids(root || n);
    if (isHtml(n, 'slot') && inShadow(n) && n.assignedNodes().length) children = n.assignedNodes();
    for (const c of children) flat(c, depth + 1);
  };
  flat(document.body, 0);
  out.push('--- computed');
  for (const e of elements) {
    const c = getComputedStyle(e);
    out.push(label(e) + ' z-index=' + c.getPropertyValue('z-index') + ' tab-size=' + c.getPropertyValue('tab-size') + ' --v=' + c.getPropertyValue('--v').trim()
      + (isHtml(e, 'slot') ? ' display=' + c.getPropertyValue('display') : ''));
  }
  return JSON.stringify(out);
}`;

const ENGINES = {
  chromium: {
    driver: ['/opt/chromedriver/chromedriver', ['--port=9515', '--allowed-ips=127.0.0.1']],
    port: 9515,
    capabilities: {
      browserName: 'chrome',
      webSocketUrl: true,
      'goog:chromeOptions': {
        binary: '/opt/chrome/chrome',
        args: ['--headless=new', '--no-sandbox', '--disable-gpu', '--disable-dev-shm-usage', '--no-first-run', '--disable-extensions',
          '--disable-background-networking', '--disable-component-update', '--disable-sync', '--no-proxy-server', '--host-resolver-rules=MAP * ~NOTFOUND'],
      },
    },
  },
  firefox: {
    driver: ['/opt/geckodriver/geckodriver', ['--port=4444', '--host=127.0.0.1', '--binary=/opt/firefox/firefox']],
    port: 4444,
    capabilities: {
      browserName: 'firefox',
      webSocketUrl: true,
      'moz:firefoxOptions': {
        binary: '/opt/firefox/firefox',
        args: ['-headless'],
        prefs: { 'app.update.enabled': false, 'network.proxy.type': 1, 'network.proxy.http': '127.0.0.1', 'network.proxy.http_port': 9, 'remote.log.level': 'Fatal' },
      },
    },
  },
};

function fail(message) {
  process.stderr.write(`shadow-driver: ${message}\n`);
  process.exit(2);
}

async function http(port, method, path, body) {
  const response = await fetch(`http://127.0.0.1:${port}${path}`, {
    method,
    headers: { 'content-type': 'application/json' },
    body: body === undefined ? undefined : JSON.stringify(body),
    signal: AbortSignal.timeout(TIMEOUT_MS),
  });
  const json = await response.json();
  if (!response.ok) throw new Error(`${method} ${path}: ${response.status} ${JSON.stringify(json).slice(0, 300)}`);
  return json.value;
}

async function main() {
  const engine = process.argv[2];
  const spec = ENGINES[engine];
  if (!spec) fail('usage: shadow_driver.mjs chromium|firefox');
  const [binary, args] = spec.driver;
  const child = spawn(binary, args, { stdio: ['ignore', 'ignore', 'ignore'] });
  child.on('error', (e) => fail(`${binary}: ${e.message}`));
  let ready = false;
  for (let i = 0; i < 100 && !ready; i++) {
    try {
      await http(spec.port, 'GET', '/status');
      ready = true;
    } catch {
      await new Promise((resolve) => setTimeout(resolve, 100));
    }
  }
  if (!ready) fail(`${binary} did not answer`);
  const session = await http(spec.port, 'POST', '/session', { capabilities: { alwaysMatch: spec.capabilities } });
  const ws = new WebSocket(session.capabilities.webSocketUrl);
  await new Promise((resolve, reject) => {
    ws.once('open', resolve);
    ws.once('error', reject);
  });
  const pending = new Map();
  let next = 1;
  ws.on('message', (data) => {
    const message = JSON.parse(data.toString());
    const waiter = pending.get(message.id);
    if (waiter) {
      pending.delete(message.id);
      waiter(message);
    }
  });
  const send = (method, params) => new Promise((resolve, reject) => {
    const id = next++;
    const timer = setTimeout(() => reject(new Error(`${method}: no answer`)), TIMEOUT_MS);
    pending.set(id, (message) => {
      clearTimeout(timer);
      if (message.type === 'error') reject(new Error(`${method}: ${message.error}: ${message.message}`));
      else resolve(message.result);
    });
    ws.send(JSON.stringify({ id, method, params }));
  });
  const context = (await send('browsingContext.getTree', {})).contexts[0].context;
  const image = `${readFileSync('/opt/cssprop/VERSIONS', 'utf8').trim()}; driver ${readFileSync('/opt/cssprop/DRIVER_SHA', 'utf8').trim()}`;
  process.stdout.write('#' + JSON.stringify({ engine, browser: session.capabilities.browserVersion, image }) + '\n');
  const lines = createInterface({ input: process.stdin, crlfDelay: Infinity });
  const docs = [];
  for await (const line of lines) {
    if (line.length) docs.push(JSON.parse(line));
  }
  for (const text of docs) {
    await send('browsingContext.navigate', { context, url: 'data:text/html;charset=utf-8,' + encodeURIComponent(text), wait: 'complete' });
    const result = await send('script.callFunction', { functionDeclaration: DUMP, arguments: [], awaitPromise: false, target: { context }, resultOwnership: 'none' });
    if (result.type === 'exception') fail(`script: ${JSON.stringify(result.exceptionDetails).slice(0, 300)}`);
    process.stdout.write(result.result.value + '\n');
  }
  ws.close();
  child.kill('SIGKILL');
  process.exit(0);
}

main().catch((e) => fail(e.stack || String(e)));
