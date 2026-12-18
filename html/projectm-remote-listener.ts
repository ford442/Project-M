// The visualizer's half of the floating remote (projectm-remote.html): answers
// one paired remote over a BroadcastChannel. The wire format is
// @projectm/types/remote; the validators and the command allowlist are in
// projectm-remote-protocol.ts.
//
// What this page does, and does not do:
//
//   * It answers only messages addressed to its own instance id, so a remote
//     opened from one tab never drives the others.
//   * It runs only commands the host lists (the allowlist), never a name taken
//     from the message.
//   * A command that needs a user gesture (fullscreen, the audio context, a
//     popup) cannot be run from a message, which carries no transient
//     activation: it shows a one-click prompt on the page and runs on the click.
//   * It sends nothing until a remote says HELLO, and stops when the remote
//     says BYE or has been silent for REMOTE_STALE_MS. It has no timer of its
//     own to wake the page: state goes out when it changes.

import type {
    RemoteCommandDescriptor,
    RemoteCommandStatus,
    RemoteCommandValue,
    RemoteState,
    VisualizerToRemoteMessage,
} from '@projectm/types/remote';

import type { CommandOutcome } from './projectm-commands.js';
import { createLogger } from './projectm-log.js';
import {
    REMOTE_CHANNEL_NAME,
    REMOTE_PROTOCOL_VERSION,
    REMOTE_STALE_MS,
    parseRemoteToVisualizer,
} from './projectm-remote-protocol.js';

const logger = createLogger('remote-listener');

/** How long the click prompt waits before the command is given up on. */
export const REMOTE_PROMPT_TIMEOUT_MS = 20000;

/** The commands a page offers its remote: the command registry (projectm-commands.ts). */
export interface RemoteCommandHost {
    /** What the remote may run now. */
    describe(): RemoteCommandDescriptor[];
    /** Runs one, starting synchronously. Never rejects. */
    run(id: string, arg?: RemoteCommandValue): Promise<CommandOutcome>;
}

/** The part of {@link RemoteState} the page owns; the preset is the listener's, from `pm:preset-loaded`. */
export type RemotePageState = Omit<RemoteState, 'preset'>;

export interface RemoteListenerOptions {
    /** This visualizer's id: what the remote's `?target=` names. */
    instanceId: string;
    commands: RemoteCommandHost;
    /** The state the page owns (the lock, the toggles, the slider values); read at each push. */
    getState: () => RemotePageState;
    /** Where `pm:preset-loaded` is dispatched. */
    windowRef: Pick<Window, 'addEventListener' | 'removeEventListener'>;
    /** Where the gesture prompt goes; without it a gesture command is refused. */
    documentRef?: Document;
    channelCtor?: typeof BroadcastChannel;
    now?: () => number;
    setTimeoutFn?: typeof setTimeout;
    clearTimeoutFn?: typeof clearTimeout;
}

export interface RemoteListener {
    /** The page's state changed outside a remote command (the lock from the panel or a key). */
    notifyStateChanged(): void;
    /** Whether a remote has said HELLO recently enough that state is being pushed. */
    isAttached(): boolean;
    /** Closes the channel, removes the prompt and the preset listener. */
    dispose(): void;
}

interface PendingGesture {
    id: number;
    descriptor: RemoteCommandDescriptor;
    prompt: HTMLElement;
    timer: ReturnType<typeof setTimeout>;
}

const NOOP_LISTENER: RemoteListener = { notifyStateChanged() {}, isAttached: () => false, dispose() {} };

export function setupRemoteListener(options: RemoteListenerOptions): RemoteListener {
    const { instanceId, commands, getState, windowRef, documentRef } = options;
    const Channel = options.channelCtor ?? (typeof BroadcastChannel === 'undefined' ? undefined : BroadcastChannel);
    if (!Channel) return NOOP_LISTENER;
    const now = options.now ?? (() => Date.now());
    const setTimer = options.setTimeoutFn ?? setTimeout;
    const clearTimer = options.clearTimeoutFn ?? clearTimeout;

    const channel = new Channel(REMOTE_CHANNEL_NAME);
    let disposed = false;
    let lastHeard: number | null = null;
    let lastPushed = '';
    let preset: RemoteState['preset'] = null;
    let pending: PendingGesture | null = null;

    const post = (message: VisualizerToRemoteMessage): void => {
        if (disposed) return;
        try {
            channel.postMessage(message);
        } catch (error) {
            logger.warn('remote post failed', error);
        }
    };

    const isAttached = (): boolean => lastHeard !== null && now() - lastHeard < REMOTE_STALE_MS;

    const currentState = (): RemoteState => ({ ...getState(), preset });

    const ack = (id: number, command: string, status: RemoteCommandStatus, message?: string): void => {
        post({
            v: REMOTE_PROTOCOL_VERSION,
            target: instanceId,
            type: 'ACK',
            from: 'main',
            id,
            command,
            status,
            ...(message ? { message } : {}),
        });
    };

    /** STATE, but only to an attached remote and only when it differs from what it was last sent. */
    const pushState = (): void => {
        if (!isAttached()) return;
        const state = currentState();
        const key = JSON.stringify(state);
        if (key === lastPushed) return;
        lastPushed = key;
        post({ v: REMOTE_PROTOCOL_VERSION, target: instanceId, type: 'STATE', from: 'main', state });
    };

    const welcome = (): void => {
        const state = currentState();
        lastPushed = JSON.stringify(state);
        post({
            v: REMOTE_PROTOCOL_VERSION,
            target: instanceId,
            type: 'WELCOME',
            from: 'main',
            commands: commands.describe(),
            state,
        });
    };

    /** Runs a command now, in the page's own task; reports how it went once it has. */
    const execute = (id: number, descriptor: RemoteCommandDescriptor, arg?: RemoteCommandValue): void => {
        void commands.run(descriptor.id, arg).then((outcome) => {
            ack(id, descriptor.id, outcome.status, outcome.message);
            pushState();
        });
    };

    const dropPending = (status: RemoteCommandStatus | null): void => {
        const current = pending;
        if (!current) return;
        pending = null;
        clearTimer(current.timer);
        current.prompt.remove();
        if (status) ack(current.id, current.descriptor.id, status);
    };

    const promptForGesture = (id: number, descriptor: RemoteCommandDescriptor, arg?: RemoteCommandValue): boolean => {
        if (!documentRef?.body) return false;
        dropPending('rejected');
        const prompt = documentRef.createElement('button');
        prompt.type = 'button';
        prompt.setAttribute('data-pm-remote-prompt', descriptor.id);
        prompt.textContent = `Tap to ${descriptor.gestureHint ?? descriptor.label.toLowerCase()}`;
        prompt.title = `The remote asked for “${descriptor.label}”; the browser needs a click on this page to allow it.`;
        // Above the control panel (--pm-z-panel in docs/HOST_LAYER.md).
        prompt.style.cssText =
            'position:fixed;left:50%;top:24px;transform:translateX(-50%);z-index:3400;padding:12px 22px;' +
            'font:600 15px system-ui,sans-serif;color:#fff;background:#1d4ed8;border:1px solid #60a5fa;' +
            'border-radius:8px;box-shadow:0 8px 32px rgba(0,0,0,.6);cursor:pointer';
        prompt.addEventListener('click', (event) => {
            event.stopPropagation();
            if (pending?.prompt !== prompt) return;
            dropPending(null);
            // Run inside the click handler: the click is the activation the browser API needs.
            execute(id, descriptor, arg);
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

    channel.onmessage = (event: MessageEvent) => {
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
                const descriptor = commands.describe().find((command) => command.id === message.command);
                if (!descriptor) {
                    ack(message.id, message.command, 'rejected');
                    return;
                }
                if (!descriptor.needsGesture) {
                    execute(message.id, descriptor, message.arg);
                    return;
                }
                if (promptForGesture(message.id, descriptor, message.arg))
                    ack(message.id, descriptor.id, 'needs-gesture');
                else ack(message.id, descriptor.id, 'rejected');
                return;
            }
        }
    };

    const onPresetLoaded = (event: Event): void => {
        const detail = (event as CustomEvent<{ name?: unknown; path?: unknown } | null>).detail;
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
