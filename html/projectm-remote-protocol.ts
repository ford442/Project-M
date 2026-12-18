// The floating remote's protocol, runtime half: the channel and version, the
// validators both pages run on what they receive, and the URL the shell opens
// the remote at. The commands a remote may run are the command registry's
// (projectm-commands.ts), not a list here. The message types are in
// @projectm/types/remote, with the rules (pairing, who sends what and when).

import type {
    RemoteChannelName,
    RemoteMessage,
    RemoteProtocolVersion,
    RemoteToVisualizerMessage,
    VisualizerToRemoteMessage,
} from '@projectm/types/remote';

export const REMOTE_CHANNEL_NAME: RemoteChannelName = 'projectm-remote-channel';
export const REMOTE_PROTOCOL_VERSION: RemoteProtocolVersion = 1;

/** The remote says HELLO this often. */
export const REMOTE_HELLO_INTERVAL_MS = 4000;
/**
 * A remote that has not been heard from for this long is gone (a crashed tab
 * sends no BYE): the visualizer stops pushing state, and the remote shows
 * "Lost connection" after it has not been answered for as long.
 */
export const REMOTE_STALE_MS = REMOTE_HELLO_INTERVAL_MS * 2.5;

/** The page the shell opens, relative to the visualizer's own URL. */
export const REMOTE_PAGE = './projectm-remote.html';
/** The window name: one remote window, re-paired by opening it from another tab. */
export const REMOTE_WINDOW_NAME = 'projectm-remote';
export const REMOTE_WINDOW_FEATURES = 'width=360,height=520,resizable=yes,scrollbars=no';

/** A new id for a visualizer instance: one per shell boot. */
export function createInstanceId(cryptoRef: Pick<Crypto, 'randomUUID'> | undefined = globalThis.crypto): string {
    if (typeof cryptoRef?.randomUUID === 'function') return cryptoRef.randomUUID();
    return `pm-${Date.now().toString(36)}-${Math.random().toString(36).slice(2, 10)}`;
}

/** Where the shell opens the remote for `instanceId`: the remote page beside `pageHref`, with `?target=`. */
export function buildRemoteUrl(pageHref: string, instanceId: string): string {
    const url = new URL(REMOTE_PAGE, pageHref);
    url.search = '';
    url.hash = '';
    url.searchParams.set('target', instanceId);
    return url.href;
}

/** The `target` a remote page was opened for, or null when it was opened without one. */
export function readRemoteTarget(pageHref: string): string | null {
    try {
        const target = new URL(pageHref).searchParams.get('target');
        return target ? target : null;
    } catch {
        return null;
    }
}

const TO_VISUALIZER = new Set<string>(['HELLO', 'BYE', 'CMD'] satisfies RemoteToVisualizerMessage['type'][]);
const TO_REMOTE = new Set<string>(['WELCOME', 'STATE', 'ACK'] satisfies VisualizerToRemoteMessage['type'][]);

/**
 * A message addressed to the visualizer `target`, or null: not a remote
 * message, another version, another target, or malformed. Anything else on the
 * channel (another page's traffic, a future version's messages) is ignored.
 */
export function parseRemoteToVisualizer(data: unknown, target: string): RemoteToVisualizerMessage | null {
    const message = parseEnvelope(data, target, 'remote', TO_VISUALIZER);
    if (!message) return null;
    if (message.type === 'CMD') {
        if (typeof message.command !== 'string' || !Number.isSafeInteger(message.id)) return null;
        if ('arg' in message && typeof message.arg !== 'string' && !Number.isFinite(message.arg)) return null;
    }
    return message as unknown as RemoteToVisualizerMessage;
}

/** A message from the visualizer `target`, or null (same rules). */
export function parseVisualizerToRemote(data: unknown, target: string): VisualizerToRemoteMessage | null {
    const message = parseEnvelope(data, target, 'main', TO_REMOTE);
    if (!message) return null;
    if (message.type === 'WELCOME' && !Array.isArray(message.commands)) return null;
    if ((message.type === 'WELCOME' || message.type === 'STATE') && !isObject(message.state)) return null;
    if (message.type === 'ACK' && (typeof message.command !== 'string' || !Number.isSafeInteger(message.id)))
        return null;
    return message as unknown as VisualizerToRemoteMessage;
}

function parseEnvelope(
    data: unknown,
    target: string,
    from: RemoteMessage['from'],
    types: ReadonlySet<string>
): Record<string, unknown> | null {
    if (!isObject(data)) return null;
    if (data.v !== REMOTE_PROTOCOL_VERSION || data.target !== target || data.from !== from) return null;
    if (typeof data.type !== 'string' || !types.has(data.type)) return null;
    return data;
}

function isObject(value: unknown): value is Record<string, unknown> {
    return typeof value === 'object' && value !== null;
}
