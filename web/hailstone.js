const canvas = document.getElementById('canvas');
const statusEl = document.getElementById('status');
const logEl = document.getElementById('log');
const folderInput = document.getElementById('folder');
const chooseBtn = document.getElementById('choose-btn');

let started = false;
const lines = [];

function print(text) {
    lines.push(text);
    if (lines.length > 2000) lines.splice(0, lines.length - 2000);
    console.log(text);
}

function printErr(text) {
    lines.push(text);
    if (lines.length > 2000) lines.splice(0, lines.length - 2000);
    console.warn(text);
}

function showLog() {
    const tail = lines.slice(-30).join('\n');
    logEl.textContent = tail;
    logEl.style.display = 'block';
    document.getElementById('start-panel').style.display = 'flex'; // hidden while the program runs
}

function onAbort() {
    statusEl.textContent = 'Hailstone stopped.';
    showLog();
}

function onExit(code) {
    if (code !== 0) return onAbort();
    statusEl.textContent = 'Hailstone has closed. Reload the page to start it again.';
    chooseBtn.style.display = canvas.style.display = 'none';
    document.getElementById('start-panel').style.display = 'flex';
}

canvas.addEventListener('contextmenu', e => e.preventDefault());

chooseBtn.addEventListener('click', () => folderInput.click());

folderInput.addEventListener('change', async () => {
    if (started) return;

    const files = folderInput.files;
    if (!files || files.length === 0) return;

    if (!window.crossOriginIsolated) {
        statusEl.textContent = 'This page must be served with cross-origin isolation (see docs/web.md).';
        return;
    }

    const testCanvas = document.createElement('canvas');
    const gl = testCanvas.getContext('webgl2');
    if (!gl) {
        statusEl.textContent = 'This browser has no WebGL 2.';
        return;
    }
    const loseCtx = gl.getExtension('WEBGL_lose_context');
    if (loseCtx) loseCtx.loseContext();

    const pickedFiles = [];
    let hasEqgame = false;
    let hasS3d = false;

    for (let i = 0; i < files.length; i++) {
        const file = files[i];
        const full = file.webkitRelativePath || '';
        const slashIdx = full.indexOf('/');
        if (slashIdx === -1) continue;
        const path = full.slice(slashIdx + 1);
        if (!path) continue;
        if (/[\n\t]/.test(path)) continue;
        pickedFiles.push({ path, file });
        if (/^eqgame\.exe$/i.test(path)) hasEqgame = true;
        if (/\.s3d$/i.test(path)) hasS3d = true;
    }

    if (!hasEqgame && !hasS3d) {
        statusEl.textContent = 'That folder has no EverQuest files.';
        return;
    }

    const zone = new URLSearchParams(window.location.search).get('zone');
    if (zone !== null && !/^[a-z0-9_]+$/i.test(zone)) {
        statusEl.textContent = 'Invalid zone name.';
        return;
    }

    started = true;
    // The browser's storage takes one writer: a second tab would lose its settings, or the first one's.
    const alone = await new Promise(resolve => navigator.locks.request('hailstone', { ifAvailable: true }, lock => {
        resolve(lock !== null);
        return lock && new Promise(() => {}); // held until the page goes
    }));
    if (!alone) {
        started = false;
        statusEl.textContent = 'Hailstone is already open in another tab.';
        folderInput.value = ''; // the same folder can be picked again
        return;
    }
    statusEl.textContent = '';
    document.getElementById('start-panel').style.display = 'none';
    canvas.style.display = 'block';
    canvas.focus();

    const factory = (await import('./hailstone-client.mjs')).default;
    // The program's frames (src/platform/web/web_canvas.cpp): the newest is shown at the next refresh, and each one
    // that has come is counted off, so the program knows how far ahead it is.
    const screen = canvas.getContext('bitmaprenderer');
    let next = null;
    let counters = [];
    const show = () => {
        if (next) screen.transferFromImageBitmap(next);
        next = null;
        for (const counter of counters) Atomics.sub(module.HEAP32, counter >>> 2, 1);
        counters = [];
    };
    const showFrame = (frame, counter) => {
        if (!counters.length) requestAnimationFrame(show);
        next?.close();
        next = frame;
        counters.push(counter);
        window.hailstoneFrames = (window.hailstoneFrames || 0) + 1;
    };

    window.hailstoneLog = lines;
    const module = await factory({
        canvas,
        showFrame,
        pickedFiles,
        noInitialRun: true,
        print,
        printErr,
        onAbort,
        onExit
    });

    window.hailstone = module;

    const args = ['--renderer', 'opengl', '--game-dir', '/game'];
    if (zone !== null) args.push('--zone', zone);
    // For web/tests/drive.mjs. Not from the page's address: a link could then name another login server.
    args.push(...(window.hailstoneArgs ?? []));

    module.callMain(args);
});
