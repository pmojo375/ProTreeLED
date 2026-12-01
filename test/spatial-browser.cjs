// Development-only smoke test: node + Playwright, Chromium via CHROMIUM_BIN if needed.
const { chromium } = require('playwright');
const { readFileSync } = require('node:fs');
const path = require('node:path');
const http = require('node:http');
const assert = require('node:assert/strict');

async function main() {
  let index = -1,
    seq = 0,
    saved,
    angle = 0;
  const server = http.createServer(async (req, res) => {
    const chunks = [];
    for await (const chunk of req) chunks.push(chunk);
    const data = Buffer.concat(chunks);
    const json = (obj) => {
      res.setHeader('Content-Type', 'application/json');
      res.end(JSON.stringify(obj));
    };
    switch (req.url) {
      case '/xyz-state':
        return json({ pixels: 3, valid: !!saved });
      case '/rings/state':
      case '/sides/state':
        return json({ ends: [] });
      case '/xyz-command':
        index = Number(new URLSearchParams(data.toString()).get('index'));
        return res.end(String(++seq));
      case '/xyz-ack':
        return res.end(String(seq));
      case '/xyz-save': {
        const start = data.indexOf('T3D1');
        assert.ok(start >= 0);
        saved = data.subarray(start, start + 36);
        return res.end('Saved');
      }
      case '/xyz-file':
        return res.end(saved);
      default: {
        const file = {
          '/mapping': 'mapping.html',
          '/spatial-core.mjs': 'spatial-core.mjs',
          '/mapping.mjs': 'mapping.mjs',
        }[req.url];
        if (!file) {
          res.writeHead(404);
          return res.end();
        }
        res.setHeader('Content-Type', file.endsWith('.mjs') ? 'text/javascript' : 'text/html');
        res.end(readFileSync(path.join(__dirname, '../data', file)));
      }
    }
  });
  await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve));
  let browser;
  try {
    browser = await chromium.launch({
      executablePath: process.env.CHROMIUM_BIN,
      args: ['--no-sandbox'],
    });
    const page = await browser.newPage({ viewport: { width: 420, height: 840 } });
    page.setDefaultTimeout(10000);
    const errors = [];
    page.on('pageerror', (e) => errors.push(e.message));
    page.on('dialog', (d) => d.accept());
    await page.exposeFunction('mockPosition', () => ({ index, angle }));
    await page.addInitScript(() => {
      navigator.mediaDevices.getUserMedia = async () => {
        const canvas = document.createElement('canvas');
        canvas.width = 320;
        canvas.height = 240;
        const c = canvas.getContext('2d');
        setInterval(async () => {
          const { index, angle } = await window.mockPosition();
          c.fillStyle = 'black';
          c.fillRect(0, 0, 320, 240);
          if (index >= 0) {
            c.fillStyle = 'white';
            const t = (angle * Math.PI) / 180;
            c.fillRect(
              160 + (index - 1) * (8 * Math.cos(t) - 5 * Math.sin(t)),
              180 - index * 44,
              4,
              4,
            );
          }
        }, 20);
        return canvas.captureStream(30);
      };
      navigator.mediaDevices.enumerateDevices = async () => [];
    });
    await page.goto('http://127.0.0.1:' + server.address().port + '/mapping');
    const text = (id, value) =>
      page.waitForFunction(
        ([id, v]) => document.getElementById(id).textContent.includes(v),
        [id, value],
      );
    await text('message', 'Ready');
    await page.click('#camera');
    await text('guide', 'Tap top');
    await page.click('details summary');
    await page.fill('#delay', '90');
    for (angle of [0, 90, 180, 270]) {
      await page.selectOption('#view', String(angle));
      const overlay = page.locator('#overlay'),
        rect = await overlay.boundingBox();
      for (const [x, y] of [
        [160, 15],
        [160, 225],
        [70, 225],
        [245, 225],
      ])
        await overlay.click({
          position: { x: (x * rect.width) / 320, y: (y * rect.height) / 240 },
        });
      if (angle === 0) {
        await page.click('#probe');
        await text('message', 'detected at');
        await page.click('#scan');
        await page.click('#pause');
        await text('pause', 'Resume');
        await page.click('#cancel');
        await text('message', 'canceled');
      }
      await page.click('#scan');
      await text('completed', angle + '° (3 visible)');
    }
    await text('coverage', '3 mapped');
    await page.click('#save');
    await text('message', 'Saved to');
    assert.equal(saved.length, 36);
    await page.reload();
    await text('message', 'Restored');
    await text('coverage', '3 mapped');
    await page.evaluate(() => localStorage.clear());
    await page.reload();
    await text('message', 'Showing the saved');
    await page.click('#verify');
    await text('coverage', '3 mapped');
    assert.equal(index, 0);
    assert.deepEqual(errors, []);
    console.log(
      'Mobile Chromium: camera, references, scans, coverage, save, reload, physical verification command passed.',
    );
  } finally {
    await browser?.close();
    server.close();
  }
}
main().catch((e) => {
  console.error(e);
  process.exitCode = 1;
});
