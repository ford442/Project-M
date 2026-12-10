// projectm-remote-listener.js
// Tiny listener the main shell can import to accept commands from the remote.
// Kept separate so the shell stays clean and this can be optional.

const CHANNEL = 'projectm-remote-channel';

/**
 * @param {{ actions: Record<string, () => void>, getState?: () => { locked?: boolean, presetName?: string } }} opts
 * @returns {() => void} dispose
 */
export function setupRemoteListener({ actions, getState }) {
  if (typeof BroadcastChannel === 'undefined') return () => {};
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
        try { fn(); } catch (e) { console.warn('[remote] action failed', e); }
      }
      // Echo state after command
      setTimeout(sendState, 50);
    }
  };

  // Periodic state push so remote stays in sync even without commands
  const iv = setInterval(sendState, 3000);

  return () => {
    clearInterval(iv);
    channel.close();
  };
}
