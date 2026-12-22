// Drives the browser build in headless Chromium (docs/web.md "Checking it").
import { spawn } from 'node:child_process';
import { mkdtemp, readFile, rm, writeFile } from 'node:fs/promises';
import { createServer } from 'node:net';
import { tmpdir } from 'node:os';
import { join, dirname, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

// ── CLI ────────────────────────────────────────────────────────────────────────
const argv = process.argv.slice(2);
function getArg(name) { const i = argv.indexOf('--' + name); return i !== -1 && i + 1 < argv.length ? argv[i + 1] : undefined; }
function getAllArgs(name) { return argv.flatMap((a, i) => a === '--' + name && i + 1 < argv.length ? [argv[i + 1]] : []); } // a value may start with --
function hasFlag(name) { return argv.includes('--' + name); }

const siteDir = resolve(getArg('site') ?? '.');
const gameDir = resolve(getArg('game') ?? '.');
const zone = getArg('zone') ?? 'qeynos2';
const seconds = +(getArg('seconds') ?? 25);
const shotPath = getArg('shot');
const extraArgs = getAllArgs('arg');
const keys = getArg('keys') ?? '';
const chromiumBin = getArg('chromium') ?? '/usr/bin/chromium';
const useGpu = hasFlag('gpu');

// ── helpers ────────────────────────────────────────────────────────────────────
function freePort() {
    return new Promise(r => {
        const s = createServer();
        s.listen(0, '127.0.0.1', () => { const p = s.address().port; s.close(() => r(p)); });
    });
}

function sleep(ms) { return new Promise(r => setTimeout(r, ms)); }

// ── CDP client ─────────────────────────────────────────────────────────────────
class CDP {
    constructor(ws) { this.ws = ws; this.id = 0; this.pending = new Map(); this.handlers = new Map(); }
    static async connect(url) {
        const ws = new WebSocket(url);
        await new Promise((res, rej) => { ws.onopen = res; ws.onerror = rej; });
        const cdp = new CDP(ws);
        ws.onmessage = e => {
            const msg = JSON.parse(e.data);
            if (msg.id !== undefined && cdp.pending.has(msg.id)) {
                const { resolve: res, reject: rej } = cdp.pending.get(msg.id);
                cdp.pending.delete(msg.id);
                msg.error ? rej(new Error(JSON.stringify(msg.error))) : res(msg.result);
            } else if (msg.method) {
                for (const h of cdp.handlers.get(msg.method) ?? []) h(msg.params);
            }
        };
        return cdp;
    }
    send(method, params = {}) {
        const id = ++this.id;
        return new Promise((resolve, reject) => {
            this.pending.set(id, { resolve, reject });
            this.ws.send(JSON.stringify({ id, method, params }));
        });
    }
    on(method, handler) {
        if (!this.handlers.has(method)) this.handlers.set(method, []);
        this.handlers.get(method).push(handler);
    }
    close() { this.ws.close(); }
}

// ── main ───────────────────────────────────────────────────────────────────────
const errors = [];
const exceptions = [];
let serverProc, chromiumProc, tmpDir;
async function cleanUp() {
    const gone = chromiumProc && new Promise(r => chromiumProc.once('exit', r));
    chromiumProc?.kill();
    serverProc?.kill();
    await Promise.race([gone, sleep(3000)]); // it writes to its folder until then
    if (tmpDir) await rm(tmpDir, { recursive: true, force: true }).catch(() => {});
}
const watchdog = setTimeout(async () => {
    console.log(JSON.stringify({ ok: false, error: 'timed out', errors }));
    await cleanUp();
    process.exit(1);
}, (seconds + 45) * 1000);

try {
    // 1. Start HTTP server
    const port = await freePort();
    const servePy = join(dirname(fileURLToPath(import.meta.url)), '..', 'serve.py');
    serverProc = spawn('python3', [servePy, siteDir, '--port', String(port)], { stdio: 'ignore' });

    // Start Chromium
    tmpDir = await mkdtemp(join(tmpdir(), 'hailstone-'));
    const chromeArgs = [
        '--headless=new',
        '--remote-debugging-port=0',
        `--user-data-dir=${tmpDir}`,
        '--window-size=1280,720',
        '--no-first-run',
    ];
    if (useGpu) {
        chromeArgs.push('--use-angle=vulkan', '--enable-gpu', '--ignore-gpu-blocklist');
    } else {
        chromeArgs.push('--use-angle=swiftshader', '--enable-unsafe-swiftshader');
    }
    chromiumProc = spawn(chromiumBin, chromeArgs, { stdio: 'ignore' });

    // Poll for DevToolsActivePort
    const portFile = join(tmpDir, 'DevToolsActivePort');
    let devtoolsPort;
    for (let i = 0; i < 150; i++) {
        try {
            const content = await readFile(portFile, 'utf8');
            const line = content.trim().split('\n')[0];
            if (line && /^\d+$/.test(line)) { devtoolsPort = +line; break; }
        } catch {}
        await sleep(100);
    }
    if (!devtoolsPort) throw new Error('Chromium did not write DevToolsActivePort within 15 s');

    // Wait for server to be ready
    await sleep(500);

    // 2. Open page via CDP
    const versionResp = await fetch(`http://127.0.0.1:${devtoolsPort}/json/version`);
    const { webSocketDebuggerUrl: browserWS } = await versionResp.json();
    const browserCDP = await CDP.connect(browserWS);

    const { targetId } = await browserCDP.send('Target.createTarget', { url: 'about:blank' });
    const { sessionId } = await browserCDP.send('Target.attachToTarget', { targetId, flatten: true });

    // Create a session-scoped CDP wrapper
    class SessionCDP {
        constructor(browserCDP, sessionId) { this.browserCDP = browserCDP; this.sessionId = sessionId; this.id = 0; this.pending = new Map(); this.handlers = new Map(); }
        send(method, params = {}) {
            const id = ++this.id;
            return new Promise((resolve, reject) => {
                this.pending.set(id, { resolve, reject });
                this.browserCDP.ws.send(JSON.stringify({ id, method, params, sessionId: this.sessionId }));
            });
        }
        on(method, handler) {
            if (!this.handlers.has(method)) this.handlers.set(method, []);
            this.handlers.get(method).push(handler);
        }
    }

    // Patch browser CDP to route session messages
    const origOnMessage = browserCDP.ws.onmessage;
    browserCDP.ws.onmessage = e => {
        const msg = JSON.parse(e.data);
        if (msg.id !== undefined && browserCDP.pending.has(msg.id)) {
            const { resolve: res, reject: rej } = browserCDP.pending.get(msg.id);
            browserCDP.pending.delete(msg.id);
            msg.error ? rej(new Error(JSON.stringify(msg.error))) : res(msg.result);
        } else if (msg.sessionId) {
            // Route to session handlers — we need a session CDP instance
            // We'll handle this via the session's own pending map
            for (const [sid, sess] of sessions) {
                if (msg.sessionId === sid) {
                    if (msg.id !== undefined && sess.pending.has(msg.id)) {
                        const { resolve: res, reject: rej } = sess.pending.get(msg.id);
                        sess.pending.delete(msg.id);
                        msg.error ? rej(new Error(JSON.stringify(msg.error))) : res(msg.result);
                    } else if (msg.method) {
                        for (const h of sess.handlers.get(msg.method) ?? []) h(msg.params);
                    }
                }
            }
        } else if (msg.method) {
            for (const h of browserCDP.handlers.get(msg.method) ?? []) h(msg.params);
        }
    };

    const sessions = new Map();
    const cdp = new SessionCDP(browserCDP, sessionId);
    sessions.set(sessionId, cdp);

    await cdp.send('Runtime.enable');
    await cdp.send('Page.enable');
    await cdp.send('DOM.enable');

    // Collect console messages and exceptions
    cdp.on('Runtime.consoleAPICalled', params => {
        const text = (params.args ?? []).map(a => a.value ?? a.description ?? '').join(' ');
        if (/error/i.test(text)) errors.push(text);
    });
    cdp.on('Runtime.exceptionThrown', params => {
        const desc = params.exceptionDetails?.exception?.description ?? params.exceptionDetails?.text ?? 'unknown';
        errors.push(desc);
        exceptions.push(desc);
    });

    // Navigate to the page
    const url = new URL(`http://127.0.0.1:${port}/`);
    url.searchParams.set('zone', zone);
    for (const a of extraArgs) url.searchParams.append('arg', a);
    await cdp.send('Page.navigate', { url: url.href });

    // Wait for page load
    await sleep(2000);

    // 3. Set file input files on #folder
    const { root } = await cdp.send('DOM.getDocument');
    const { nodeId } = await cdp.send('DOM.querySelector', { nodeId: root.nodeId, selector: '#folder' });
    if (nodeId) {
        await cdp.send('DOM.setFileInputFiles', { files: [gameDir], nodeId });
    }

    // 4. Wait for frames
    let firstFrameSeconds = null;
    const startTime = Date.now();
    for (let i = 0; i < seconds * 10; i++) {
        const result = await cdp.send('Runtime.evaluate', { expression: 'window.hailstoneFrames || 0' });
        if (result.result.value > 0) { firstFrameSeconds = (Date.now() - startTime) / 1000; break; }
        await sleep(100);
    }

    // Measure FPS for 5 s
    let framesPerSecond = 0;
    let wasmMB = 0;
    if (firstFrameSeconds !== null) {
        const before = await cdp.send('Runtime.evaluate', { expression: 'window.hailstoneFrames || 0' });
        const t0 = Date.now();
        await sleep(5000);
        const after = await cdp.send('Runtime.evaluate', { expression: 'window.hailstoneFrames || 0' });
        framesPerSecond = (after.result.value - before.result.value) / ((Date.now() - t0) / 1000);

        const memResult = await cdp.send('Runtime.evaluate', {
            expression: 'window.hailstone?.wasmMemory?.buffer?.byteLength ?? 0'
        });
        wasmMB = (memResult.result.value / (1024 * 1024)).toFixed(2);
    }

    // 5. Key input
    if (keys) {
        for (const key of keys) {
            const code = `Key${key.toUpperCase()}`;
            const keyCode = key.toUpperCase().charCodeAt(0);
            await cdp.send('Input.dispatchKeyEvent', { type: 'keyDown', code, key, windowsVirtualKeyCode: keyCode });
            await sleep(2000);
            await cdp.send('Input.dispatchKeyEvent', { type: 'keyUp', code, key, windowsVirtualKeyCode: keyCode });
        }
    }

    // 6. Screenshot
    if (shotPath) {
        const { data } = await cdp.send('Page.captureScreenshot', { format: 'png' });
        await writeFile(shotPath, Buffer.from(data, 'base64'));
    }

    // 7. Output
    const lastLogResult = await cdp.send('Runtime.evaluate', {
        expression: '(window.hailstoneLog ?? []).slice(-25)', returnByValue: true
    });
    const lastLog = lastLogResult.result.value ?? [];

    const ok = firstFrameSeconds !== null && exceptions.length === 0;
    console.log(JSON.stringify({ ok, framesPerSecond, wasmMB: +wasmMB, firstFrameSeconds, errors, lastLog }, null, 1));
    clearTimeout(watchdog);
    process.exitCode = ok ? 0 : 1;
} catch (err) {
    console.log(JSON.stringify({ ok: false, error: err.message }));
    process.exitCode = 1;
} finally {
    clearTimeout(watchdog);
    await cleanUp();
}
process.exit();
