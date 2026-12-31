// GENERATED from projectm-params.ts by scripts/build_html_ts.mjs — do not edit.
// Edit the .ts, then run `npm run build:html` (CI: npm run check:html-build).
import { MESH_AUTO_LOW_THRESHOLD_CORES, PARAM_DEFS } from './projectm-param-defs.js';
export { CONTEXT_PROFILE_NAMES, MESH_AUTO_LOW_THRESHOLD_CORES, PARAM_DEFS } from './projectm-param-defs.js';
const resolvedParams = /* @__PURE__ */ new WeakSet();
function parseBool(raw, def) {
    const text = raw.trim().toLowerCase();
    if (text === '1' || text === 'true') return true;
    if (text === '0' || text === 'false') return false;
    if (text === '' && def.bare) return true;
    return void 0;
}
function parseNumber(raw, integer) {
    const value = integer ? parseInt(raw, 10) : parseFloat(raw);
    return Number.isFinite(value) ? value : void 0;
}
function inRange(value, def) {
    return (def.min === void 0 || value >= def.min) && (def.max === void 0 || value <= def.max);
}
function parseRaw(raw, def) {
    switch (def.kind) {
        case 'bool':
            return parseBool(raw, def);
        case 'int':
        case 'float': {
            const value = parseNumber(raw, def.kind === 'int');
            return value !== void 0 && inRange(value, def) ? value : void 0;
        }
        case 'autoFloat': {
            if (raw.trim().toLowerCase() === 'auto') return 'auto';
            const value = parseNumber(raw, false);
            return value !== void 0 && value >= def.min ? value : void 0;
        }
        case 'enum': {
            const value = def.ignoreCase ? raw.trim().toLowerCase() : raw;
            return def.values.includes(value) ? value : void 0;
        }
        case 'string':
            return raw !== '' && (!def.allow || def.allow.test(raw)) ? raw : void 0;
    }
}
function readStored(storage, key) {
    try {
        return storage ? storage.getItem(key) : null;
    } catch {
        return null;
    }
}
export function resolveMeshQuality(requested, hardwareConcurrency) {
    if (requested === 'low' || requested === 'high') return requested;
    return (hardwareConcurrency || 1) < MESH_AUTO_LOW_THRESHOLD_CORES ? 'low' : 'high';
}
export function resolveParams(source, storage, env = {}) {
    const query = typeof source === 'string' ? new URLSearchParams(source) : (source ?? new URLSearchParams());
    const values = {};
    const explicit = [];
    for (const key of Object.keys(PARAM_DEFS)) {
        const def = PARAM_DEFS[key];
        let value;
        const fromUrl = query.get(key);
        if (fromUrl !== null) value = parseRaw(fromUrl, def);
        if (value === void 0 && def.storageKey !== void 0) {
            const stored = readStored(storage, def.storageKey);
            if (stored !== null) value = parseRaw(stored, def);
        }
        if (value !== void 0) explicit.push(key);
        values[key] = value ?? def.default;
    }
    values['meshQuality'] = resolveMeshQuality(values['meshQuality'], env.hardwareConcurrency);
    values['explicit'] = Object.freeze(explicit);
    const resolved = Object.freeze(values);
    resolvedParams.add(resolved);
    return resolved;
}
export function isResolvedParams(value) {
    return typeof value === 'object' && value !== null && resolvedParams.has(value);
}
function pageStorage(host) {
    try {
        return host?.localStorage ?? null;
    } catch {
        return null;
    }
}
function pageCores(host) {
    try {
        return host?.navigator?.hardwareConcurrency;
    } catch {
        return void 0;
    }
}
export function paramsFrom(source, storage, env) {
    if (isResolvedParams(source)) return source;
    if (source === void 0 || source === null) return resolveLocationParams();
    return resolveParams(
        source,
        storage === void 0 ? pageStorage(globalThis) : storage,
        env ?? { hardwareConcurrency: pageCores(globalThis) }
    );
}
export function resolveLocationParams(host = globalThis) {
    let search = '';
    try {
        search = host?.location?.search ?? '';
    } catch {
        search = '';
    }
    return resolveParams(search, pageStorage(host), { hardwareConcurrency: pageCores(host) });
}
export function withQueryParam(search, key, value) {
    const next = new URLSearchParams(search);
    next.set(key, value);
    return next.toString();
}
export function buildQuery(values) {
    const query = new URLSearchParams();
    for (const [key, value] of Object.entries(values)) {
        if (value === void 0) continue;
        const text = typeof value === 'boolean' ? (value ? '1' : '0') : String(value);
        if (parseRaw(text, PARAM_DEFS[key]) !== value) {
            throw new RangeError(`?${key}= cannot hold ${text}`);
        }
        query.set(key, text);
    }
    return query.toString();
}
export function setLocationQueryParam(host, key, value) {
    host.location.search = withQueryParam(host.location.search, key, value);
}
