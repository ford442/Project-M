// projectm-remote-listener.js
// Tiny listener the main shell can import to accept commands from the remote.
// Kept separate so the shell stays clean and this can be optional.

import { createLogger } from './projectm-log.js';

const logger = createLogger('remote-listener');

const CHANNEL = 'projectm-remote-channel';

/**
 * @param {{ actions: Record<string, () => void>, getState?: () => { locked?: boolean, presetName?: string } }} opts
 * @returns {{ dispose: () => void }} Closes the channel and stops the state push.
 */
export function setupRemoteListener({ actions, getState }) {
    if (typeof BroadcastChannel === 'undefined') return { dispose: () => {} };
    const channel = new BroadcastChannel(CHANNEL);

    const sendState = () => {
        const state = getState?.() ?? {};
        channel.postMessage({
            type: 'STATE',
            from: 'main',
            locked: state.locked,
            presetName: state.presetName,
        });
    };

    channel.onmessage = (ev) => {
        const msg = ev.data;
        if (!msg || msg.from !== 'remote') return;
        if (msg.type === 'HELLO') {
            sendState();
            return;
        }
        if (msg.type === 'CMD' && msg.payload?.action) {
            const fn = actions[msg.payload.action];
            if (typeof fn === 'function') {
                try {
                    fn();
                } catch (e) {
                    logger.warn('action failed', e);
                }
            }
            // Echo state after command
            setTimeout(sendState, 50);
        }
    };

    // Periodic state push so remote stays in sync even without commands
    const iv = setInterval(sendState, 3000);

    return {
        dispose: () => {
            clearInterval(iv);
            channel.close();
        },
    };
}
