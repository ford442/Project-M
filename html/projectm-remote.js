// projectm-remote.js
// Floating remote control for Project-M. Opens as its own window/tab and
// talks to the main visualizer via BroadcastChannel.
//
// Commands map 1:1 to the shell actions already defined in projectm-app-shell.js.

const CHANNEL = 'projectm-remote-channel';
const HEARTBEAT_MS = 4000;

const channel = new BroadcastChannel(CHANNEL);
const statusEl = document.getElementById('status');
const presetEl = document.getElementById('preset');
const remote = document.getElementById('remote');
const header = document.getElementById('header');

let lastSeen = 0;
let connected = false;

/**
 * @param {string} text
 * @param {boolean} ok
 */
function setStatus(text, ok) {
    if (!statusEl) return;
    statusEl.textContent = text;
    statusEl.className = ok ? 'connected' : 'disconnected';
}

/**
 * @param {string} type
 * @param {unknown} [payload]
 */
function send(type, payload) {
    channel.postMessage({ type, payload, from: 'remote' });
}

// Dragging
/** @type {{ x: number, y: number } | null} */
let drag = null;
if (header && remote) {
    header.addEventListener('pointerdown', (e) => {
        if (e.target instanceof Element && e.target.closest('button')) return;
        const rect = remote.getBoundingClientRect();
        drag = {
            x: e.clientX - rect.left,
            y: e.clientY - rect.top,
        };
        header.setPointerCapture(e.pointerId);
    });
    header.addEventListener('pointermove', (e) => {
        if (!drag) return;
        remote.style.left = `${e.clientX - drag.x}px`;
        remote.style.top = `${e.clientY - drag.y}px`;
        remote.style.right = 'auto';
        remote.style.bottom = 'auto';
    });
    header.addEventListener('pointerup', () => {
        drag = null;
    });
}

// Buttons
document.querySelectorAll('[data-action]').forEach((btn) => {
    if (!(btn instanceof HTMLElement)) return;
    btn.addEventListener('click', () => {
        const action = btn.dataset.action;
        if (action) send('CMD', { action });
    });
});

// Listen for state from main
/** @param {MessageEvent} ev */
channel.onmessage = (ev) => {
    const msg = ev.data;
    if (!msg || msg.from === 'remote') return;
    lastSeen = Date.now();
    if (!connected) {
        connected = true;
        setStatus('Connected', true);
    }
    if (msg.type === 'STATE') {
        if (presetEl && msg.presetName) presetEl.textContent = `Preset: ${msg.presetName}`;
        if (msg.locked !== undefined) {
            const lockBtn = document.querySelector('[data-action="lockPreset"]');
            if (lockBtn) lockBtn.textContent = msg.locked ? 'Unlock' : 'Lock';
        }
    }
};

// Heartbeat / reconnect
setInterval(() => {
    send('HELLO');
    if (Date.now() - lastSeen > HEARTBEAT_MS * 2) {
        connected = false;
        setStatus('Lost connection', false);
    }
}, HEARTBEAT_MS);

// Initial hello
send('HELLO');
setStatus('Connecting…', false);
