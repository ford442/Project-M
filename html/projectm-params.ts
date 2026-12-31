// projectm-params.ts
//
// The registry of the host page's URL parameters and the localStorage settings
// that back them: one table, one resolver, one reader of `location.search`.
//
// Before this module about fifty keys were read through twenty separate
// `new URLSearchParams(location.search)` calls, and eight of them were read in
// two places with different rules (`?governor=` empty meant "off the stored
// value" in one and "on" in the other; `?meshQuality=auto` was mapped through
// `hardwareConcurrency` here and passed through raw there). Now:
//
//   * PARAM_DEFS (projectm-param-defs.ts) declares each key once: type, default, storage key, the
//     topologies it applies to (the main-thread engine, the render worker, or
//     both), and a doc line. docs/HOST_LAYER.md's parameter table is generated
//     from it (`npm run build:params-docs`).
//   * resolveParams(search, storage) turns a query string into one frozen
//     ResolvedParams, called once at boot and passed down. A module that needs
//     a value takes it from there, never from `location`.
//   * resolveLocationParams() is the only place the host layer reads
//     `location.search`; eslint.config.mjs bans `URLSearchParams` anywhere else
//     in html/ and tests/web/params-registry.test.mjs scans for stragglers.
//
// Resolution order for a key: the URL value, then its storage key, then the
// default. A value that does not parse (or is empty) counts as absent, so a
// stale `?governor=` or a garbled stored setting falls through instead of
// pinning the page to something nobody asked for.
//
// The render worker has no `location` or localStorage of its own, so the page
// resolves once and hands the worker the result (ProjectMContext options).

import { MESH_AUTO_LOW_THRESHOLD_CORES, PARAM_DEFS } from './projectm-param-defs.js';
import type {
    AutoFloatParam,
    BoolParam,
    EnumParam,
    FloatParam,
    IntParam,
    ParamDef,
    StringParam,
} from './projectm-param-defs.js';

export { CONTEXT_PROFILE_NAMES, MESH_AUTO_LOW_THRESHOLD_CORES, PARAM_DEFS } from './projectm-param-defs.js';
export type * from './projectm-param-defs.js';

export type ParamKey = keyof typeof PARAM_DEFS;

type ValueOf<D extends ParamDef> = D extends BoolParam
    ? boolean
    : D extends IntParam | FloatParam
      ? number
      : D extends AutoFloatParam
        ? number | 'auto'
        : D extends EnumParam
          ? D['values'][number] | (D['default'] extends null ? null : never)
          : D extends StringParam
            ? string | (D['default'] extends null ? null : never)
            : never;

type ParamValues = { -readonly [K in ParamKey]: ValueOf<(typeof PARAM_DEFS)[K]> };

/**
 * What resolveParams() returns: every key's value, frozen. `meshQuality` is
 * already resolved to a concrete tier. `explicit` lists the keys the URL or
 * storage set (as opposed to the default).
 */
export type ResolvedParams = Readonly<Omit<ParamValues, 'meshQuality'> & { meshQuality: 'low' | 'high' }> & {
    readonly explicit: readonly ParamKey[];
};

/** The part of URLSearchParams the resolver uses. */
export interface QueryLike {
    get(name: string): string | null;
}

/** The part of Storage the resolver uses. */
export interface StorageLike {
    getItem(key: string): string | null;
}

export interface ParamsEnv {
    /** navigator.hardwareConcurrency, for `meshQuality=auto`. */
    readonly hardwareConcurrency?: number | undefined;
}

/** Anything a module may be handed where it needs the page's parameters. */
export type ParamsSource = ResolvedParams | QueryLike | string | null | undefined;

const resolvedParams = new WeakSet<object>();

function parseBool(raw: string, def: BoolParam): boolean | undefined {
    const text = raw.trim().toLowerCase();
    if (text === '1' || text === 'true') return true;
    if (text === '0' || text === 'false') return false;
    if (text === '' && def.bare) return true;
    return undefined;
}

function parseNumber(raw: string, integer: boolean): number | undefined {
    const value = integer ? parseInt(raw, 10) : parseFloat(raw);
    return Number.isFinite(value) ? value : undefined;
}

function inRange(value: number, def: { min?: number; max?: number }): boolean {
    return (def.min === undefined || value >= def.min) && (def.max === undefined || value <= def.max);
}

function parseRaw(raw: string, def: ParamDef): boolean | number | string | undefined {
    switch (def.kind) {
        case 'bool':
            return parseBool(raw, def);
        case 'int':
        case 'float': {
            const value = parseNumber(raw, def.kind === 'int');
            return value !== undefined && inRange(value, def) ? value : undefined;
        }
        case 'autoFloat': {
            if (raw.trim().toLowerCase() === 'auto') return 'auto';
            const value = parseNumber(raw, false);
            return value !== undefined && value >= def.min ? value : undefined;
        }
        case 'enum': {
            const value = def.ignoreCase ? raw.trim().toLowerCase() : raw;
            return def.values.includes(value) ? value : undefined;
        }
        case 'string':
            return raw !== '' && (!def.allow || def.allow.test(raw)) ? raw : undefined;
    }
}

function readStored(storage: StorageLike | null | undefined, key: string): string | null {
    try {
        return storage ? storage.getItem(key) : null;
    } catch {
        return null; // blocked (private mode, sandboxed iframe)
    }
}

/**
 * `auto` mesh quality for a machine: `low` below MESH_AUTO_LOW_THRESHOLD_CORES
 * logical cores, else `high`; `low`/`high` pass through. The one rule both
 * topologies and `setMeshQuality()` share.
 */
export function resolveMeshQuality(requested: string | null | undefined, hardwareConcurrency?: number): 'low' | 'high' {
    if (requested === 'low' || requested === 'high') return requested;
    return (hardwareConcurrency || 1) < MESH_AUTO_LOW_THRESHOLD_CORES ? 'low' : 'high';
}

/**
 * The page's parameters from a query string (leading `?` optional) or a
 * URLSearchParams, with `storage` consulted for keys the URL does not set. Pure:
 * it reads nothing from the page. Called once at boot.
 */
export function resolveParams(
    source: string | QueryLike | null | undefined,
    storage?: StorageLike | null,
    env: ParamsEnv = {}
): ResolvedParams {
    const query: QueryLike =
        typeof source === 'string' ? new URLSearchParams(source) : (source ?? new URLSearchParams());
    const values: Record<string, unknown> = {};
    const explicit: ParamKey[] = [];
    for (const key of Object.keys(PARAM_DEFS) as ParamKey[]) {
        const def: ParamDef = PARAM_DEFS[key];
        let value: boolean | number | string | undefined;
        const fromUrl = query.get(key);
        if (fromUrl !== null) value = parseRaw(fromUrl, def);
        if (value === undefined && def.storageKey !== undefined) {
            const stored = readStored(storage, def.storageKey);
            if (stored !== null) value = parseRaw(stored, def);
        }
        if (value !== undefined) explicit.push(key);
        values[key] = value ?? def.default;
    }
    values['meshQuality'] = resolveMeshQuality(values['meshQuality'] as string, env.hardwareConcurrency);
    values['explicit'] = Object.freeze(explicit);
    const resolved = Object.freeze(values) as ResolvedParams;
    resolvedParams.add(resolved);
    return resolved;
}

/** Whether `value` came out of resolveParams(). */
export function isResolvedParams(value: unknown): value is ResolvedParams {
    return typeof value === 'object' && value !== null && resolvedParams.has(value);
}

/** The window-ish object resolveLocationParams() reads. */
export interface LocationHost {
    readonly location?: { readonly search?: string } | undefined;
    readonly localStorage?: StorageLike | undefined;
    readonly navigator?: { readonly hardwareConcurrency?: number } | undefined;
}

function pageStorage(host: LocationHost | null | undefined): StorageLike | null {
    try {
        return host?.localStorage ?? null;
    } catch {
        return null; // sandboxed iframe: access itself throws
    }
}

function pageCores(host: LocationHost | null | undefined): number | undefined {
    try {
        return host?.navigator?.hardwareConcurrency;
    } catch {
        return undefined;
    }
}

/**
 * `source` as ResolvedParams, for entry points that accept what a caller or a
 * test has on hand. Already resolved: itself. Nothing (`undefined`/`null`): the
 * page's own, as resolveLocationParams(). A query string or URLSearchParams:
 * resolved against `storage`, which defaults to the page's localStorage (pass
 * `null` for none) and the page's core count.
 */
export function paramsFrom(source: ParamsSource, storage?: StorageLike | null, env?: ParamsEnv): ResolvedParams {
    if (isResolvedParams(source)) return source;
    if (source === undefined || source === null) return resolveLocationParams();
    return resolveParams(
        source,
        storage === undefined ? pageStorage(globalThis as LocationHost) : storage,
        env ?? { hardwareConcurrency: pageCores(globalThis as LocationHost) }
    );
}

/**
 * The page's own parameters: `location.search`, localStorage and
 * `navigator.hardwareConcurrency`, each guarded (a sandboxed iframe throws on
 * localStorage access). The only function in html/ that reads `location.search`.
 */
export function resolveLocationParams(
    host: LocationHost | null | undefined = globalThis as LocationHost
): ResolvedParams {
    let search = '';
    try {
        search = host?.location?.search ?? '';
    } catch {
        search = '';
    }
    return resolveParams(search, pageStorage(host), { hardwareConcurrency: pageCores(host) });
}

/**
 * `search` with one key set, every other key kept. For the redirects that put a
 * parameter in the URL (the WASM picker): they rewrite the query, they do not
 * read settings from it.
 */
export function withQueryParam(search: string, key: string, value: string): string {
    const next = new URLSearchParams(search);
    next.set(key, value);
    return next.toString();
}

/**
 * A query string that sets `values`, for a link this page writes. Each value has
 * to come back from resolveParams() as it went in, so a link never holds what the
 * page that opens it would ignore; one that does not throws a RangeError.
 */
export function buildQuery(values: Partial<Record<ParamKey, boolean | number | string>>): string {
    const query = new URLSearchParams();
    for (const [key, value] of Object.entries(values)) {
        if (value === undefined) continue;
        const text = typeof value === 'boolean' ? (value ? '1' : '0') : String(value);
        if (parseRaw(text, PARAM_DEFS[key as ParamKey]) !== value) {
            throw new RangeError(`?${key}= cannot hold ${text}`);
        }
        query.set(key, text);
    }
    return query.toString();
}

/**
 * Reloads the page with `key=value` in its query (the WASM picker's way of
 * switching bundles), every other parameter kept.
 */
export function setLocationQueryParam(host: { location: { search: string } }, key: ParamKey, value: string): void {
    host.location.search = withQueryParam(host.location.search, key, value);
}
