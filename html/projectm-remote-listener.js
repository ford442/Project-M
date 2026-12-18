// GENERATED from projectm-remote-listener.ts by scripts/build_html_ts.mjs — do not edit.
// Edit the .ts, then run `npm run build:html` (CI: npm run check:html-build).
import { createLogger } from './projectm-log.js';
import {
    REMOTE_CHANNEL_NAME,
    REMOTE_PROTOCOL_VERSION,
    REMOTE_STALE_MS,
    parseRemoteToVisualizer,
} from './projectm-remote-protocol.js';
const logger = createLogger('remote-listener');
export const REMOTE_PROMPT_TIMEOUT_MS = 2e4;
const NOOP_LISTENER = { notifyStateChanged() {}, isAttached: () => false, dispose() {} };
export function setupRemoteListener(options) {
    const { instanceId, commands, getLocked, windowRef, documentRef } = options;
    const Channel = options.channelCtor ?? (typeof BroadcastChannel === 'undefined' ? void 0 : BroadcastChannel);
    if (!Channel) return NOOP_LISTENER;
    const now = options.now ?? (() => Date.now());
    const setTimer = options.setTimeoutFn ?? setTimeout;
    const clearTimer = options.clearTimeoutFn ?? clearTimeout;
    const channel = new Channel(REMOTE_CHANNEL_NAME);
    let disposed = false;
    let lastHeard = null;
    let lastPushed = '';
    let preset = null;
    let pending = null;
    const post = (message) => {
        if (disposed) return;
        try {
            channel.postMessage(message);
        } catch (error) {
            logger.warn('remote post failed', error);
        }
    };
    const isAttached = () => lastHeard !== null && now() - lastHeard < REMOTE_STALE_MS;
    const currentState = () => ({ locked: getLocked(), preset });
    const ack = (id, command, status) => {
        const message = {
            v: REMOTE_PROTOCOL_VERSION,
            target: instanceId,
            type: 'ACK',
            from: 'main',
            id,
            command,
            status,
        };
        post(message);
    };
    const pushState = () => {
        if (!isAttached()) return;
        const state = currentState();
        const key = JSON.stringify(state);
        if (key === lastPushed) return;
        lastPushed = key;
        post({ v: REMOTE_PROTOCOL_VERSION, target: instanceId, type: 'STATE', from: 'main', state });
    };
    const welcome = () => {
        const state = currentState();
        lastPushed = JSON.stringify(state);
        post({
            v: REMOTE_PROTOCOL_VERSION,
            target: instanceId,
            type: 'WELCOME',
            from: 'main',
            commands: commands.list(),
            state,
        });
    };
    const execute = (id, descriptor) => {
        let status = 'done';
        try {
            if (!commands.run(descriptor.id)) status = 'rejected';
        } catch (error) {
            logger.warn(`remote command ${descriptor.id} failed`, error);
            status = 'failed';
        }
        ack(id, descriptor.id, status);
        pushState();
    };
    const dropPending = (status) => {
        const current = pending;
        if (!current) return;
        pending = null;
        clearTimer(current.timer);
        current.prompt.remove();
        if (status) ack(current.id, current.descriptor.id, status);
    };
    const promptForGesture = (id, descriptor) => {
        if (!documentRef?.body) return false;
        dropPending('rejected');
        const prompt = documentRef.createElement('button');
        prompt.type = 'button';
        prompt.setAttribute('data-pm-remote-prompt', descriptor.id);
        prompt.textContent = `Tap to ${descriptor.gestureHint ?? descriptor.label.toLowerCase()}`;
        prompt.title = `The remote asked for “${descriptor.label}”; the browser needs a click on this page to allow it.`;
        prompt.style.cssText =
            'position:fixed;left:50%;top:24px;transform:translateX(-50%);z-index:3400;padding:12px 22px;font:600 15px system-ui,sans-serif;color:#fff;background:#1d4ed8;border:1px solid #60a5fa;border-radius:8px;box-shadow:0 8px 32px rgba(0,0,0,.6);cursor:pointer';
        prompt.addEventListener('click', (event) => {
            event.stopPropagation();
            if (pending?.prompt !== prompt) return;
            dropPending(null);
            execute(id, descriptor);
        });
        documentRef.body.appendChild(prompt);
        pending = {
            id,
            descriptor,
            prompt,
            timer: setTimer(() => dropPending('rejected'), REMOTE_PROMPT_TIMEOUT_MS),
        };
        return true;
    };
    channel.onmessage = (event) => {
        if (disposed) return;
        const message = parseRemoteToVisualizer(event.data, instanceId);
        if (!message) return;
        switch (message.type) {
            case 'HELLO':
                lastHeard = now();
                welcome();
                return;
            case 'BYE':
                lastHeard = null;
                lastPushed = '';
                dropPending(null);
                return;
            case 'CMD': {
                lastHeard = now();
                const descriptor = commands.list().find((command) => command.id === message.command);
                if (!descriptor) {
                    ack(message.id, message.command, 'rejected');
                    return;
                }
                if (!descriptor.needsGesture) {
                    execute(message.id, descriptor);
                    return;
                }
                if (promptForGesture(message.id, descriptor)) ack(message.id, descriptor.id, 'needs-gesture');
                else ack(message.id, descriptor.id, 'rejected');
                return;
            }
        }
    };
    const onPresetLoaded = (event) => {
        const detail = event.detail;
        if (typeof detail?.name !== 'string') return;
        preset = { name: detail.name, path: typeof detail.path === 'string' ? detail.path : detail.name };
        pushState();
    };
    windowRef.addEventListener('pm:preset-loaded', onPresetLoaded);
    return {
        notifyStateChanged: pushState,
        isAttached,
        dispose() {
            if (disposed) return;
            dropPending(null);
            disposed = true;
            windowRef.removeEventListener('pm:preset-loaded', onPresetLoaded);
            channel.onmessage = null;
            channel.close();
        },
    };
}
