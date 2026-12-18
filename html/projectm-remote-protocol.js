// GENERATED from projectm-remote-protocol.ts by scripts/build_html_ts.mjs — do not edit.
// Edit the .ts, then run `npm run build:html` (CI: npm run check:html-build).
export const REMOTE_CHANNEL_NAME = 'projectm-remote-channel';
export const REMOTE_PROTOCOL_VERSION = 1;
export const REMOTE_HELLO_INTERVAL_MS = 4e3;
export const REMOTE_STALE_MS = REMOTE_HELLO_INTERVAL_MS * 2.5;
export const REMOTE_PAGE = './projectm-remote.html';
export const REMOTE_WINDOW_NAME = 'projectm-remote';
export const REMOTE_WINDOW_FEATURES = 'width=360,height=520,resizable=yes,scrollbars=no';
export function createInstanceId(cryptoRef = globalThis.crypto) {
    if (typeof cryptoRef?.randomUUID === 'function') return cryptoRef.randomUUID();
    return `pm-${Date.now().toString(36)}-${Math.random().toString(36).slice(2, 10)}`;
}
export function buildRemoteUrl(pageHref, instanceId) {
    const url = new URL(REMOTE_PAGE, pageHref);
    url.search = '';
    url.hash = '';
    url.searchParams.set('target', instanceId);
    return url.href;
}
export function readRemoteTarget(pageHref) {
    try {
        const target = new URL(pageHref).searchParams.get('target');
        return target ? target : null;
    } catch {
        return null;
    }
}
const TO_VISUALIZER = /* @__PURE__ */ new Set(['HELLO', 'BYE', 'CMD']);
const TO_REMOTE = /* @__PURE__ */ new Set(['WELCOME', 'STATE', 'ACK']);
export function parseRemoteToVisualizer(data, target) {
    const message = parseEnvelope(data, target, 'remote', TO_VISUALIZER);
    if (!message) return null;
    if (message.type === 'CMD') {
        if (typeof message.command !== 'string' || !Number.isSafeInteger(message.id)) return null;
        if ('arg' in message && typeof message.arg !== 'string' && !Number.isFinite(message.arg)) return null;
    }
    return message;
}
export function parseVisualizerToRemote(data, target) {
    const message = parseEnvelope(data, target, 'main', TO_REMOTE);
    if (!message) return null;
    if (message.type === 'WELCOME' && !Array.isArray(message.commands)) return null;
    if ((message.type === 'WELCOME' || message.type === 'STATE') && !isObject(message.state)) return null;
    if (message.type === 'ACK' && (typeof message.command !== 'string' || !Number.isSafeInteger(message.id)))
        return null;
    return message;
}
function parseEnvelope(data, target, from, types) {
    if (!isObject(data)) return null;
    if (data.v !== REMOTE_PROTOCOL_VERSION || data.target !== target || data.from !== from) return null;
    if (typeof data.type !== 'string' || !types.has(data.type)) return null;
    return data;
}
function isObject(value) {
    return typeof value === 'object' && value !== null;
}
