/**
 * The site as deploy.py lays it out, served from the working tree: html/ at the
 * root, the preset corpora under their deployed names, and a smoke bundle under
 * whatever bundle name the page asks for. For tests that drive a real page
 * (projectm-core.html, projectm_panel2.1ink) rather than a harness page.
 *
 * Nothing here reaches the network; keepLocal() makes the browser do the same.
 */

import { createReadStream, existsSync, statSync } from 'node:fs';
import { createServer } from 'node:http';
import { dirname, extname, join, resolve, sep } from 'node:path';

const TYPES = {
    '.html': 'text/html; charset=utf-8',
    '.1ink': 'text/html; charset=utf-8',
    '.js': 'text/javascript; charset=utf-8',
    '.mjs': 'text/javascript; charset=utf-8',
    '.json': 'application/json',
    '.wasm': 'application/wasm',
    '.milk': 'text/plain',
    '.wav': 'audio/wav',
    '.jpg': 'image/jpeg',
    '.png': 'image/png',
};

/** Deployed folder -> repo folder (DEPLOY_PRESET_DIRS in deploy.py). */
const FOLDERS = {
    custom_milk_fixed: 'presets/custom',
    weeks_presets: 'presets/weeks',
    presets: 'presets',
    textures: 'textures',
};

/**
 * @param {string} root Repository root.
 * @param {string} modulePath The bundle's .js, absolute.
 * @param {Record<string, Buffer | string>} [files] Extra files by site path (`songs/a.wav`).
 * @param {Record<string, string>} [extraHeaders] Sent over the ones below.
 */
export function createSiteServer(root, modulePath, files = {}, extraHeaders = {}) {
    const locate = (path) => {
        const bundle = /(?:^|\/)projectm-v\.[0-9a-z]+-thread(\.[^/]+)$/.exec(path);
        if (bundle) return join(dirname(modulePath), modulePath.split(sep).pop().replace(/\.js$/, bundle[1]));
        const [folder, ...rest] = path.split('/');
        return FOLDERS[folder] ? resolve(root, FOLDERS[folder], ...rest) : resolve(root, 'html', path);
    };
    return createServer((request, response) => {
        const path = decodeURIComponent(new URL(request.url, 'http://127.0.0.1').pathname).slice(1);
        const headers = {
            'Content-Type': TYPES[extname(path)] ?? 'application/octet-stream',
            'Cross-Origin-Opener-Policy': 'same-origin',
            'Cross-Origin-Embedder-Policy': 'require-corp',
            'Cross-Origin-Resource-Policy': 'same-origin',
            'Cache-Control': 'no-store',
            ...extraHeaders,
        };
        if (Object.hasOwn(files, path)) {
            response.writeHead(200, headers).end(files[path]);
            return;
        }
        const file = locate(path);
        if (!file.startsWith(root + sep) || !existsSync(file) || !statSync(file).isFile()) {
            response.writeHead(404).end('Not found');
            return;
        }
        response.writeHead(200, headers);
        createReadStream(file).pipe(response);
    });
}

/**
 * Fails every request to another host, and returns the list they are noted in.
 *
 * @param {import('playwright').BrowserContext} context
 * @returns {Promise<string[]>}
 */
export async function keepLocal(context) {
    const outside = [];
    await context.route(
        (url) => url.hostname !== '127.0.0.1' && /^https?:$/.test(url.protocol),
        (route) => {
            outside.push(route.request().url());
            return route.abort();
        }
    );
    return outside;
}
