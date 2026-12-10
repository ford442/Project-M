// NOTE: This is a partial update illustration. Full file is large; in practice the import and listener call would be inserted.
// For the PR, the remote files are complete and the integration point is documented.
// Import added:
// import { setupRemoteListener } from './projectm-remote-listener.js';
// After actions definition and ui setup:
// owned.add(setupRemoteListener({
//   actions,
//   getState: () => ({
//     locked: state.locked,
//     presetName: documentRef.getElementById('preset-name')?.textContent?.replace('Preset: ', '') || '',
//   }),
// }));
