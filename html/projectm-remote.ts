// The floating remote: projectm-remote.html's script. It opens as its own
// window beside a visualizer and drives that one visualizer over a
// BroadcastChannel (wire format: @projectm/types/remote; the visualizer's half
// is projectm-remote-listener.ts).
//
// The remote knows no commands of its own. It draws a button for each command
// the visualizer lists in its WELCOME, so a command added on the page appears
// here without editing the HTML, and it shows what became of each press: done,
// waiting for a click on the visualizer (browser APIs that need a user gesture),
// or not run.

import type {
    RemoteCommandDescriptor,
    RemoteCommandGroup,
    RemoteState,
    RemoteToVisualizerMessage,
} from '@projectm/types/remote';

import {
    REMOTE_CHANNEL_NAME,
    REMOTE_HELLO_INTERVAL_MS,
    REMOTE_PROTOCOL_VERSION,
    REMOTE_STALE_MS,
    parseVisualizerToRemote,
    readRemoteTarget,
} from './projectm-remote-protocol.js';

const GROUP_ORDER: readonly RemoteCommandGroup[] = ['preset', 'view', 'audio', 'panel'];

export interface RemoteBootOptions {
    windowRef?: Window;
    channelCtor?: typeof BroadcastChannel;
    now?: () => number;
    setIntervalFn?: typeof setInterval;
    clearIntervalFn?: typeof clearInterval;
}

export interface RemotePage {
    dispose(): void;
}

/** Wires the remote page's elements to the channel. */
export function bootRemote(documentRef: Document, options: RemoteBootOptions = {}): RemotePage {
    const windowRef = options.windowRef ?? documentRef.defaultView ?? window;
    const Channel = options.channelCtor ?? (typeof BroadcastChannel === 'undefined' ? undefined : BroadcastChannel);
    const now = options.now ?? (() => Date.now());
    const setTimer = options.setIntervalFn ?? setInterval;
    const clearTimer = options.clearIntervalFn ?? clearInterval;

    const statusEl = documentRef.getElementById('status');
    const presetEl = documentRef.getElementById('preset');
    const noteEl = documentRef.getElementById('note');
    const controlsEl = documentRef.getElementById('controls');
    const remoteEl = documentRef.getElementById('remote');
    const headerEl = documentRef.getElementById('header');

    const setStatus = (text: string, ok: boolean): void => {
        if (!statusEl) return;
        statusEl.textContent = text;
        statusEl.className = ok ? 'connected' : 'disconnected';
    };
    const setNote = (text: string): void => {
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
    let commands: RemoteCommandDescriptor[] = [];
    let commandsKey = '';
    let state: RemoteState = { locked: false, preset: null };
    const buttons = new Map<string, HTMLButtonElement>();
    /** Presses the visualizer has not finished with, by CMD id. */
    const inFlight = new Map<number, { button: HTMLButtonElement | undefined; label: string }>();

    const post = (message: RemoteToVisualizerMessage): void => {
        if (disposed) return;
        try {
            channel.postMessage(message);
        } catch {
            // A closed channel: the page is going away.
        }
    };
    const hello = (): void => post({ v: REMOTE_PROTOCOL_VERSION, target, type: 'HELLO', from: 'remote' });

    const applyConnection = (): void => {
        for (const button of buttons.values()) button.disabled = !connected;
    };

    const applyState = (next: RemoteState): void => {
        state = next;
        if (presetEl) presetEl.textContent = `Preset: ${next.preset?.name ?? '--'}`;
        for (const command of commands) {
            if (!command.toggles) continue;
            buttons.get(command.id)?.setAttribute('aria-pressed', next[command.toggles] ? 'true' : 'false');
        }
    };

    const press = (command: RemoteCommandDescriptor): void => {
        nextId += 1;
        inFlight.set(nextId, { button: buttons.get(command.id), label: command.label });
        setNote('');
        post({ v: REMOTE_PROTOCOL_VERSION, target, type: 'CMD', from: 'remote', id: nextId, command: command.id });
    };

    const renderCommands = (list: RemoteCommandDescriptor[]): void => {
        commands = list;
        buttons.clear();
        if (!controlsEl) return;
        controlsEl.replaceChildren();
        const rank = (group: RemoteCommandGroup): number => GROUP_ORDER.indexOf(group);
        const ordered = [...list].sort((a, b) => rank(a.group) - rank(b.group));
        ordered.forEach((command, index) => {
            const button = documentRef.createElement('button');
            button.type = 'button';
            button.textContent = command.label;
            button.dataset.command = command.id;
            if (index === 0) button.classList.add('primary');
            if (command.group === 'panel') button.classList.add('full');
            if (command.toggles) button.setAttribute('aria-pressed', 'false');
            if (command.needsGesture) button.title = 'Needs a click on the visualizer window to finish';
            button.addEventListener('click', () => press(command));
            controlsEl.appendChild(button);
            buttons.set(command.id, button);
        });
        applyConnection();
        applyState(state);
    };

    const markConnected = (): void => {
        lastSeen = now();
        if (connected) return;
        connected = true;
        setStatus('Connected', true);
        setNote('');
        applyConnection();
    };

    channel.onmessage = (event: MessageEvent) => {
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

    const onPageHide = (): void => post({ v: REMOTE_PROTOCOL_VERSION, target, type: 'BYE', from: 'remote' });
    windowRef.addEventListener('pagehide', onPageHide);

    setStatus('Connecting…', false);
    hello();

    return {
        dispose() {
            if (disposed) return;
            onPageHide();
            disposed = true;
            clearTimer(heartbeat);
            windowRef.removeEventListener('pagehide', onPageHide);
            channel.onmessage = null;
            channel.close();
            stopDragging();
        },
    };
}

/** Lets the header drag the remote around its window. Returns the unwiring function. */
function wireDrag(remote: HTMLElement | null, header: HTMLElement | null): () => void {
    if (!remote || !header) return () => {};
    let drag: { x: number; y: number } | null = null;
    const onDown = (e: PointerEvent): void => {
        if (e.target instanceof Element && e.target.closest('button')) return;
        const rect = remote.getBoundingClientRect();
        drag = { x: e.clientX - rect.left, y: e.clientY - rect.top };
        header.setPointerCapture(e.pointerId);
    };
    const onMove = (e: PointerEvent): void => {
        if (!drag) return;
        remote.style.left = `${e.clientX - drag.x}px`;
        remote.style.top = `${e.clientY - drag.y}px`;
        remote.style.right = 'auto';
        remote.style.bottom = 'auto';
    };
    const onUp = (): void => {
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
