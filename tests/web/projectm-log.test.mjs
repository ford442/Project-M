import assert from 'node:assert/strict';
import { readdirSync, readFileSync, statSync } from 'node:fs';
import { join, relative } from 'node:path';
import test from 'node:test';

import { createLogger } from '../../html/projectm-log.js';

test('every level goes to the sink with a [pm:<module>] prefix as its own first argument', () => {
    const lines = [];
    const sink = Object.fromEntries(['debug', 'info', 'log', 'warn', 'error'].map((level) => [level, (...args) => lines.push([level, ...args])]));
    const logger = createLogger('song-loader', { sink });
    const failure = new Error('x');
    logger.debug('a');
    logger.info('b', 1);
    logger.log('c');
    logger.warn('d', failure);
    logger.error('e');
    assert.equal(logger.prefix, '[pm:song-loader]');
    assert.deepEqual(lines, [
        ['debug', '[pm:song-loader]', 'a'],
        ['info', '[pm:song-loader]', 'b', 1],
        ['log', '[pm:song-loader]', 'c'],
        ['warn', '[pm:song-loader]', 'd', failure],
        ['error', '[pm:song-loader]', 'e'],
    ]);
});

test('the console is looked up per call: a swapped console.warn still sees the module', () => {
    const logger = createLogger('late');
    const original = console.warn;
    const seen = [];
    console.warn = (...args) => seen.push(args);
    try {
        logger.warn('after the swap');
    } finally {
        console.warn = original;
    }
    assert.deepEqual(seen, [['[pm:late]', 'after the swap']]);
});

// The source rule: html/ speaks to the console only through createLogger().
// Excluded: vendored code, the classic-script Worker/Worklet files (no module
// imports there), and the legacy FLAC example sources.
const ROOT = join(import.meta.dirname, '..', '..', 'html');
const EXCLUDED_DIRS = new Set(['flac-decode', 'vendor', 'generated', 'worklets', 'xm-player', 'node_modules']);
const EXCLUDED_FILES = new Set(['projectm-log.js', 'projectm-render-worker.js', 'projectm-render-worker.ts', 'projectm-redirect-stub.js']);

function* sources(dir) {
    for (const name of readdirSync(dir)) {
        const path = join(dir, name);
        if (statSync(path).isDirectory()) {
            if (!EXCLUDED_DIRS.has(name)) yield* sources(path);
        } else if (/\.(js|ts)$/.test(name) && !name.endsWith('.d.ts') && !/^bundle\./.test(name) && !EXCLUDED_FILES.has(name)) {
            yield path;
        }
    }
}

test('no html/ module calls console.* directly or hand-writes a [projectM…] prefix', () => {
    const offenders = [];
    for (const path of sources(ROOT)) {
        const code = readFileSync(path, 'utf8')
            .replace(/\/\*[\s\S]*?\*\//g, '')
            .replace(/(^|[^:])\/\/[^\n]*/g, '$1');
        if (/\bconsole\.(log|info|warn|error|debug)\(/.test(code)) offenders.push(`${relative(ROOT, path)}: console.*`);
        if (/['"`]\[(?:projectM|ProjectM|B3HD)[^\]]*\]/.test(code)) offenders.push(`${relative(ROOT, path)}: ad-hoc prefix`);
    }
    assert.deepEqual(offenders, [], 'log through createLogger(<module>) from projectm-log.js');
});
