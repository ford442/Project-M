// The one logger for the host layer: every console line from html/ carries a
// `[pm:<module>]` prefix, so a bug report's console can be filtered by module
// (`pm:song-loader`) or by layer (`pm:`) without knowing which of the 22
// historical prefixes ("[projectM]", "[projectMBridge]", "[ProjectMContext]"…)
// a given file happened to use.
//
// The console is looked up on every call, not captured at creation, so a test
// (or a host page) that swaps `console.warn` after a module loaded still sees
// that module's output.

/** @typedef {'debug' | 'info' | 'log' | 'warn' | 'error'} LogLevel */

/**
 * @typedef {object} Logger
 * @property {string} prefix `[pm:<module>]`
 * @property {(...args: unknown[]) => void} debug
 * @property {(...args: unknown[]) => void} info
 * @property {(...args: unknown[]) => void} log
 * @property {(...args: unknown[]) => void} warn
 * @property {(...args: unknown[]) => void} error
 */

/**
 * @param {string} moduleName The file's name without `projectm-` or the extension (`song-loader`, `app-shell/engine`).
 * @param {{ sink?: Pick<Console, LogLevel> }} [options] Where lines go; the page console by default.
 * @returns {Logger}
 */
export function createLogger(moduleName, { sink } = {}) {
    const prefix = `[pm:${moduleName}]`;
    /** @param {LogLevel} level */
    const emit =
        (level) =>
        /** @param {unknown[]} args */
        (...args) => {
            (sink ?? console)[level](prefix, ...args);
        };
    return {
        prefix,
        debug: emit('debug'),
        info: emit('info'),
        log: emit('log'),
        warn: emit('warn'),
        error: emit('error'),
    };
}
