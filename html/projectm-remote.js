// GENERATED from projectm-remote.ts by scripts/build_html_ts.mjs — do not edit.
// Edit the .ts, then run `npm run build:html` (CI: npm run check:html-build).
import {
    REMOTE_CHANNEL_NAME,
    REMOTE_HELLO_INTERVAL_MS,
    REMOTE_PROTOCOL_VERSION,
    REMOTE_STALE_MS,
    parseVisualizerToRemote,
    readRemoteTarget,
} from './projectm-remote-protocol.js';
const GROUP_ORDER = ['preset', 'mashup', 'view', 'capture', 'audio', 'effects', 'rhythm', 'performance', 'panel'];
export const REMOTE_SLIDER_INTERVAL_MS = 50;
const UNSET = '—';
const SLIDER_SETTLE_MS = 400;
export function bootRemote(documentRef, options = {}) {
    const windowRef = options.windowRef ?? documentRef.defaultView ?? window;
    const Channel = options.channelCtor ?? (typeof BroadcastChannel === 'undefined' ? void 0 : BroadcastChannel);
    const now = options.now ?? (() => Date.now());
    const setTimer = options.setIntervalFn ?? setInterval;
    const clearTimer = options.clearIntervalFn ?? clearInterval;
    const setOnce = options.setTimeoutFn ?? setTimeout;
    const clearOnce = options.clearTimeoutFn ?? clearTimeout;
    const statusEl = documentRef.getElementById('status');
    const presetEl = documentRef.getElementById('preset');
    const noteEl = documentRef.getElementById('note');
    const controlsEl = documentRef.getElementById('controls');
    const remoteEl = documentRef.getElementById('remote');
    const headerEl = documentRef.getElementById('header');
    const setStatus = (text, ok) => {
        if (!statusEl) return;
        statusEl.textContent = text;
        statusEl.className = ok ? 'connected' : 'disconnected';
    };
    const setNote = (text) => {
        if (noteEl) noteEl.textContent = text;
    };
    const stopDragging = wireDrag(remoteEl, headerEl);
    const target = readRemoteTarget(windowRef.location.href);
    if (!target || !Channel) {
        setStatus(target ? 'Unsupported browser' : 'Not paired', false);
        setNote(
            target
                ? 'This browser has no BroadcastChannel, so the remote cannot reach the visualizer.'
                : 'Open this remote with the Remote button on the visualizer, so it knows which tab to control.'
        );
        return { dispose: stopDragging };
    }
    const channel = new Channel(REMOTE_CHANNEL_NAME);
    let disposed = false;
    let connected = false;
    let lastSeen = 0;
    let nextId = 0;
    let commands = [];
    let commandsKey = '';
    let state = { locked: false, flashLimit: false, switchOnBars: false, values: {}, preset: null };
    const buttons = /* @__PURE__ */ new Map();
    const sliders = /* @__PURE__ */ new Map();
    const sliderTimers = /* @__PURE__ */ new Set();
    const inFlight = /* @__PURE__ */ new Map();
    const post = (message) => {
        if (disposed) return;
        try {
            channel.postMessage(message);
        } catch {}
    };
    const hello = () => post({ v: REMOTE_PROTOCOL_VERSION, target, type: 'HELLO', from: 'remote' });
    const applyConnection = () => {
        for (const button of buttons.values()) button.disabled = !connected;
        for (const { input } of sliders.values()) input.disabled = !connected;
    };
    const applyState = (next) => {
        state = next;
        if (presetEl) presetEl.textContent = `Preset: ${next.preset?.name ?? '--'}`;
        for (const command of commands) {
            if (!command.toggles) continue;
            buttons.get(command.id)?.setAttribute('aria-pressed', next[command.toggles] ? 'true' : 'false');
        }
        for (const [id, slider] of sliders) {
            const value = next.values[id];
            slider.readout.textContent = value === void 0 ? UNSET : String(value);
            if (value !== void 0 && now() - slider.touchedAt > SLIDER_SETTLE_MS) slider.input.value = String(value);
        }
    };
    const press = (command, arg) => {
        nextId += 1;
        inFlight.set(nextId, { button: buttons.get(command.id), label: command.label });
        setNote('');
        post({
            v: REMOTE_PROTOCOL_VERSION,
            target,
            type: 'CMD',
            from: 'remote',
            id: nextId,
            command: command.id,
            ...(arg === void 0 ? {} : { arg }),
        });
    };
    const renderSlider = (command, spec) => {
        const row = documentRef.createElement('div');
        row.classList.add('full', 'slider');
        const label = documentRef.createElement('label');
        label.textContent = command.label;
        const input = documentRef.createElement('input');
        input.type = 'range';
        input.min = String(spec.min);
        input.max = String(spec.max);
        input.step = String(spec.step);
        input.value = String(spec.min);
        input.dataset.command = command.id;
        const readout = documentRef.createElement('span');
        readout.textContent = UNSET;
        let lastSent = Number.NEGATIVE_INFINITY;
        let trailing = null;
        const send = () => {
            if (trailing !== null) sliderTimers.delete(trailing);
            trailing = null;
            lastSent = now();
            press(command, Number(input.value));
        };
        const entry = { input, readout, touchedAt: Number.NEGATIVE_INFINITY };
        input.addEventListener('input', () => {
            entry.touchedAt = now();
            readout.textContent = input.value;
            if (trailing !== null) return;
            const wait = REMOTE_SLIDER_INTERVAL_MS - (now() - lastSent);
            if (wait <= 0) {
                send();
                return;
            }
            trailing = setOnce(send, wait);
            sliderTimers.add(trailing);
        });
        row.append(label, input, readout);
        sliders.set(command.id, entry);
        return row;
    };
    const renderText = (command, placeholder) => {
        const row = documentRef.createElement('div');
        row.classList.add('full', 'text');
        const input = documentRef.createElement('input');
        input.type = 'text';
        input.placeholder = placeholder;
        input.dataset.command = command.id;
        const button = documentRef.createElement('button');
        button.type = 'button';
        button.textContent = command.label;
        const submit = () => {
            const text = input.value.trim();
            if (text) press(command, text);
        };
        button.addEventListener('click', submit);
        input.addEventListener('keydown', (event) => {
            if (event.key === 'Enter') submit();
        });
        row.append(input, button);
        buttons.set(command.id, button);
        return row;
    };
    const renderChoice = (command, options2) => {
        const row = documentRef.createElement('div');
        row.classList.add('full', 'text');
        const select = documentRef.createElement('select');
        select.dataset.command = command.id;
        select.setAttribute('aria-label', command.label);
        for (const { value, label } of options2) {
            const option = documentRef.createElement('option');
            option.value = String(value);
            option.textContent = label;
            select.appendChild(option);
        }
        const button = documentRef.createElement('button');
        button.type = 'button';
        button.textContent = command.label;
        if (command.toggles) button.setAttribute('aria-pressed', 'false');
        button.addEventListener('click', () => press(command, Number(select.value || options2[0]?.value)));
        row.append(select, button);
        buttons.set(command.id, button);
        return row;
    };
    const renderCommands = (list) => {
        commands = list;
        buttons.clear();
        sliders.clear();
        for (const timer of sliderTimers) clearOnce(timer);
        sliderTimers.clear();
        if (!controlsEl) return;
        controlsEl.replaceChildren();
        const rank = (group) => GROUP_ORDER.indexOf(group);
        const ordered = [...list].sort((a, b) => rank(a.group) - rank(b.group));
        ordered.forEach((command, index) => {
            if (command.arg?.kind === 'number') {
                controlsEl.appendChild(renderSlider(command, command.arg));
                return;
            }
            if (command.arg?.kind === 'text') {
                controlsEl.appendChild(renderText(command, command.arg.placeholder));
                return;
            }
            if (command.arg?.kind === 'choice') {
                controlsEl.appendChild(renderChoice(command, command.arg.options));
                return;
            }
            const button = documentRef.createElement('button');
            button.type = 'button';
            button.textContent = command.label;
            button.dataset.command = command.id;
            if (index === 0) button.classList.add('primary');
            if (command.group === 'panel' || command.group === 'performance') button.classList.add('full');
            if (command.toggles) button.setAttribute('aria-pressed', 'false');
            if (command.needsGesture) button.title = 'Needs a click on the visualizer window to finish';
            button.addEventListener('click', () => press(command));
            controlsEl.appendChild(button);
            buttons.set(command.id, button);
        });
        applyConnection();
        applyState(state);
    };
    const markConnected = () => {
        lastSeen = now();
        if (connected) return;
        connected = true;
        setStatus('Connected', true);
        setNote('');
        applyConnection();
    };
    channel.onmessage = (event) => {
        if (disposed) return;
        const message = parseVisualizerToRemote(event.data, target);
        if (!message) return;
        markConnected();
        switch (message.type) {
            case 'WELCOME': {
                const key = JSON.stringify(message.commands);
                if (key !== commandsKey) {
                    commandsKey = key;
                    renderCommands(message.commands);
                }
                applyState(message.state);
                return;
            }
            case 'STATE':
                applyState(message.state);
                return;
            case 'ACK': {
                const pending = inFlight.get(message.id);
                if (!pending) return;
                const label = pending.label;
                if (message.status === 'needs-gesture') {
                    const hint = commands.find((command) => command.id === message.command)?.gestureHint;
                    setNote(`Waiting for a click on the visualizer${hint ? ` to ${hint}` : ''}…`);
                    pending.button?.setAttribute('data-waiting', 'true');
                    return;
                }
                inFlight.delete(message.id);
                pending.button?.removeAttribute('data-waiting');
                if (message.status === 'done') setNote('');
                else if (message.message) setNote(message.message);
                else if (message.status === 'rejected') setNote(`${label} was not run on the visualizer.`);
                else setNote(`${label} failed on the visualizer.`);
                return;
            }
        }
    };
    const heartbeat = setTimer(() => {
        hello();
        if (connected && now() - lastSeen > REMOTE_STALE_MS) {
            connected = false;
            inFlight.clear();
            setStatus('Lost connection', false);
            setNote('The visualizer is not answering. Reload it, then reopen the remote from its Remote button.');
            applyConnection();
        }
    }, REMOTE_HELLO_INTERVAL_MS);
    const onPageHide = () => post({ v: REMOTE_PROTOCOL_VERSION, target, type: 'BYE', from: 'remote' });
    windowRef.addEventListener('pagehide', onPageHide);
    setStatus('Connecting…', false);
    hello();
    return {
        dispose() {
            if (disposed) return;
            onPageHide();
            disposed = true;
            clearTimer(heartbeat);
            for (const timer of sliderTimers) clearOnce(timer);
            sliderTimers.clear();
            windowRef.removeEventListener('pagehide', onPageHide);
            channel.onmessage = null;
            channel.close();
            stopDragging();
        },
    };
}
function wireDrag(remote, header) {
    if (!remote || !header) return () => {};
    let drag = null;
    const onDown = (e) => {
        if (e.target instanceof Element && e.target.closest('button')) return;
        const rect = remote.getBoundingClientRect();
        drag = { x: e.clientX - rect.left, y: e.clientY - rect.top };
        header.setPointerCapture(e.pointerId);
    };
    const onMove = (e) => {
        if (!drag) return;
        remote.style.left = `${e.clientX - drag.x}px`;
        remote.style.top = `${e.clientY - drag.y}px`;
        remote.style.right = 'auto';
        remote.style.bottom = 'auto';
    };
    const onUp = () => {
        drag = null;
    };
    header.addEventListener('pointerdown', onDown);
    header.addEventListener('pointermove', onMove);
    header.addEventListener('pointerup', onUp);
    return () => {
        header.removeEventListener('pointerdown', onDown);
        header.removeEventListener('pointermove', onMove);
        header.removeEventListener('pointerup', onUp);
    };
}
