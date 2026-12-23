const canvas = document.getElementById('canvas');
const statusEl = document.getElementById('status');
const logEl = document.getElementById('log');
const folderInput = document.getElementById('folder');
const chooseBtn = document.getElementById('choose-btn');
const playBtn = document.getElementById('play-btn');
const fullscreenBox = document.getElementById('fullscreen');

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
    running = false;
    statusEl.textContent = 'Hailstone stopped.';
    showLog();
}

function onExit(code) {
    if (code !== 0) return onAbort();
    running = false;
    statusEl.textContent = 'Hailstone has closed. Reload the page to start it again.';
    chooseBtn.style.display = canvas.style.display = 'none';
    document.getElementById('start-panel').style.display = 'flex';
}

canvas.addEventListener('contextmenu', e => e.preventDefault());

// What the page remembers: the picked folder's handle (Chromium; other browsers ask each time) and the tick.
const remembered = new Promise((resolve, reject) => {
    const request = indexedDB.open('hailstone-page', 1);
    request.onupgradeneeded = () => request.result.createObjectStore('page');
    request.onsuccess = () => resolve(request.result);
    request.onerror = () => reject(request.error);
});
async function recall(name) {
    const request = (await remembered).transaction('page').objectStore('page').get(name);
    return new Promise((resolve, reject) => {
        request.onsuccess = () => resolve(request.result);
        request.onerror = () => reject(request.error);
    });
}
async function remember(name, value) {
    (await remembered).transaction('page', 'readwrite').objectStore('page').put(value, name);
}
const forgotten = error => console.warn('The page remembers nothing here:', error);

async function offerFolder() {
    fullscreenBox.checked = await recall('fullscreen') === true;
    const folder = await recall('folder');
    if (!folder) return;
    playBtn.textContent = `Play with ${folder.name}`;
    playBtn.hidden = false;
    chooseBtn.textContent = 'Choose another folder';
    playBtn.onclick = () => playFolder(folder).catch(refuse);
}
offerFolder().catch(forgotten);

fullscreenBox.addEventListener('change', () => remember('fullscreen', fullscreenBox.checked).catch(forgotten));

// Only a page in full screen may have the browser's own keys (Ctrl+W, Esc). The client's display setting may bring the
// full screen as well as the tick does.
document.addEventListener('fullscreenchange', () => {
    if (document.fullscreenElement) navigator.keyboard?.lock?.().catch(() => {});
    else navigator.keyboard?.unlock?.();
});
// The browser grants it only soon after a click or a key: failing that, with the first one in the game.
function enterFullscreen() {
    if (!fullscreenBox.checked || document.fullscreenElement) return;
    document.documentElement.requestFullscreen().catch(() => {
        canvas.addEventListener('pointerup', () => document.documentElement.requestFullscreen().catch(() => {}), { once: true });
    });
}

let running = false;
window.addEventListener('beforeunload', e => { if (running) e.preventDefault(); });

// Ctrl+V. The browser gives the clipboard only with its own paste event, which comes after the key and not at all once
// SDL has taken it. So the program gets the key when the text is there.
window.addEventListener('keydown', e => {
    if (!running || !e.isTrusted || e.code !== 'KeyV' || !e.ctrlKey || e.altKey || e.metaKey) return;
    e.stopImmediatePropagation();
    const { key, code, keyCode, shiftKey, repeat, location } = e;
    let sent = false;
    const send = text => {
        if (sent) return;
        sent = true;
        document.removeEventListener('paste', pasted, true);
        if (text) window.hailstone?.pasted?.(text);
        canvas.dispatchEvent(new KeyboardEvent('keydown', { key, code, keyCode, which: keyCode, shiftKey, repeat, location,
            ctrlKey: true, bubbles: true, cancelable: true }));
    };
    const pasted = p => {
        p.preventDefault();
        send(p.clipboardData?.getData('text/plain'));
    };
    document.addEventListener('paste', pasted, true);
    setTimeout(send, 100);
}, true);

function refuse(error) {
    statusEl.textContent = `Could not open that folder: ${error.message}`;
}

chooseBtn.addEventListener('click', async () => {
    if (!window.showDirectoryPicker) return folderInput.click();
    let folder;
    try {
        folder = await showDirectoryPicker({ id: 'everquest', mode: 'read' });
    } catch (error) {
        if (error.name !== 'AbortError') refuse(error); // closed without a choice
        return;
    }
    await playFolder(folder).catch(refuse);
});

// A folder's handle, new or remembered. The browser may ask the player again whether the page may read it.
async function playFolder(folder) {
    if (started) return;
    statusEl.textContent = 'The browser asks whether this page may read the folder.';
    if (await folder.requestPermission({ mode: 'read' }) !== 'granted') {
        statusEl.textContent = 'The browser did not let this page read the folder.';
        return;
    }
    enterFullscreen(); // after the question, which needs the click too
    statusEl.textContent = 'Reading the folder...';
    const files = [];
    const list = async (directory, prefix) => {
        const work = [];
        for await (const [name, entry] of directory) {
            const path = prefix + name;
            if (entry.kind === 'directory') work.push(list(entry, path + '/'));
            else work.push(entry.getFile().then(file => files.push({ path, file }), () => {})); // gone, or not ours to read
        }
        await Promise.all(work);
    };
    await list(folder, '');
    if (await play(files)) await remember('folder', folder).catch(forgotten);
}

folderInput.addEventListener('change', () => {
    enterFullscreen();
    const files = [];
    for (const file of folderInput.files ?? []) {
        const full = file.webkitRelativePath || '';
        const slash = full.indexOf('/');
        if (slash !== -1) files.push({ path: full.slice(slash + 1), file });
    }
    folderInput.value = ''; // the same folder can be picked again
    if (files.length) play(files);
});

// Starts the program on the folder's files. False when it does not start.
async function play(files) {
    if (started) return false;

    if (!window.crossOriginIsolated) {
        statusEl.textContent = 'This page must be served with cross-origin isolation (see docs/web.md).';
        return false;
    }

    const testCanvas = document.createElement('canvas');
    const gl = testCanvas.getContext('webgl2');
    if (!gl) {
        statusEl.textContent = 'This browser has no WebGL 2.';
        return false;
    }
    gl.getExtension('WEBGL_lose_context')?.loseContext();

    const pickedFiles = files.filter(({ path }) => path && !/[\n\t]/.test(path));
    if (!pickedFiles.some(({ path }) => /^eqgame\.exe$/i.test(path) || /\.s3d$/i.test(path))) {
        statusEl.textContent = 'That folder has no EverQuest files.';
        return false;
    }

    const zone = new URLSearchParams(window.location.search).get('zone');
    if (zone !== null && !/^[a-z0-9_]+$/i.test(zone)) {
        statusEl.textContent = 'Invalid zone name.';
        return false;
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
        return false;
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

    running = true;
    module.callMain(args);
    return true;
}
