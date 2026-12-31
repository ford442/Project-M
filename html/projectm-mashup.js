// GENERATED from projectm-mashup.ts by scripts/build_html_ts.mjs — do not edit.
// Edit the .ts, then run `npm run build:html` (CI: npm run check:html-build).
export const CORE_SLOTS = ['general', 'motion', 'waves', 'warp', 'comp'];
export const SLOTS = ['general', 'motion', 'waves', 'warp', 'comp', 'ext'];
export const MAX_MILK_BYTES = 1048576;
export class MilkError extends Error {
    constructor(message) {
        super(message);
        this.name = 'MilkError';
    }
}
export function bytesToText(bytes) {
    let text = '';
    for (let start = 0; start < bytes.length; start += 32768) {
        text += String.fromCharCode(...bytes.subarray(start, start + 32768));
    }
    return text;
}
export function textToBytes(text) {
    const bytes = new Uint8Array(text.length);
    for (let i = 0; i < text.length; i += 1) bytes[i] = text.charCodeAt(i) & 255;
    return bytes;
}
export function hashText(text) {
    let hash = 2166136261;
    for (let i = 0; i < text.length; i += 1) {
        hash ^= text.charCodeAt(i) & 255;
        hash = Math.imul(hash, 16777619);
    }
    return hash >>> 0;
}
export function createRandom(seed) {
    let state = seed >>> 0;
    return () => {
        state = (state + 1831565813) >>> 0;
        let t = state;
        t = Math.imul(t ^ (t >>> 15), t | 1);
        t ^= t + Math.imul(t ^ (t >>> 7), t | 61);
        return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
    };
}
const GENERAL_NAMES = [
    'fDecay',
    'fGammaAdj',
    'fVideoEchoZoom',
    'fVideoEchoAlpha',
    'nVideoEchoOrientation',
    'bRedBlueStereo',
    'bBrighten',
    'bDarken',
    'bSolarize',
    'bInvert',
    'fShader',
    'b1n',
    'b2n',
    'b3n',
    'b1x',
    'b2x',
    'b3x',
    'b1ed',
    'nWaveMode',
    'bAdditiveWaves',
    'bWaveDots',
    'bWaveThick',
    'bModWaveAlphaByVolume',
    'bMaximizeWaveColor',
    'fWaveAlpha',
    'fWaveScale',
    'fWaveSmoothing',
    'fWaveParam',
    'fModWaveAlphaStart',
    'fModWaveAlphaEnd',
    'wave_r',
    'wave_g',
    'wave_b',
    'wave_x',
    'wave_y',
    'nMotionVectorsX',
    'nMotionVectorsY',
    'mv_dx',
    'mv_dy',
    'mv_l',
    'mv_r',
    'mv_g',
    'mv_b',
    'bMotionVectorsOn',
    'mv_a',
    'bTexWrap',
    'bDarkenCenter',
    'ob_size',
    'ob_r',
    'ob_g',
    'ob_b',
    'ob_a',
    'ib_size',
    'ib_r',
    'ib_g',
    'ib_b',
    'ib_a',
];
const MOTION_NAMES = [
    'zoom',
    'rot',
    'cx',
    'cy',
    'dx',
    'dy',
    'warp',
    'sx',
    'sy',
    'fZoomExponent',
    'fWarpAnimSpeed',
    'fWarpScale',
];
const WAVE_FIELDS = [
    'enabled',
    'samples',
    'sep',
    'bSpectrum',
    'bUseDots',
    'bDrawThick',
    'bAdditive',
    'scaling',
    'smoothing',
    'r',
    'g',
    'b',
    'a',
];
const SHAPE_FIELDS = [
    'enabled',
    'sides',
    'additive',
    'thickOutline',
    'textured',
    'num_inst',
    'x',
    'y',
    'rad',
    'ang',
    'tex_ang',
    'tex_zoom',
    'r',
    'g',
    'b',
    'a',
    'r2',
    'g2',
    'b2',
    'a2',
    'border_r',
    'border_g',
    'border_b',
    'border_a',
    'image',
];
const CUSTOM_COUNT = 4;
const MAX_PASSES = 3;
const MAX_FEEDBACK = 4;
function lower(text) {
    return text.replace(/[A-Z]+/g, (run) => run.toLowerCase());
}
const SPELLING = /* @__PURE__ */ new Map();
const GENERAL_KEYS = new Set(GENERAL_NAMES.map(lower));
const MOTION_KEYS = new Set(MOTION_NAMES.map(lower));
const WAVE_KEYS = [];
const WAVE_CODE_PREFIXES = [];
for (const name of [...GENERAL_NAMES, ...MOTION_NAMES]) SPELLING.set(lower(name), name);
for (let i = 0; i < CUSTOM_COUNT; i += 1) {
    for (const [prefix, fields] of [
        [`wavecode_${i}_`, WAVE_FIELDS],
        [`shapecode_${i}_`, SHAPE_FIELDS],
    ]) {
        for (const field of fields) {
            const key = lower(prefix + field);
            WAVE_KEYS.push(key);
            SPELLING.set(key, prefix + field);
        }
    }
    WAVE_CODE_PREFIXES.push(`wave_${i}_init`, `wave_${i}_per_frame`, `wave_${i}_per_point`);
    WAVE_CODE_PREFIXES.push(`shape_${i}_init`, `shape_${i}_per_frame`);
}
export function engineInt(value, fallback) {
    if (value === void 0) return fallback;
    const match = /^[ \t\n\v\f\r]*([+-]?\d+)/.exec(value);
    if (!match) return fallback;
    const n = Number(match[1]);
    return n >= -2147483648 && n <= 2147483647 ? n : fallback;
}
export function engineFloat(value, fallback) {
    if (value === void 0) return fallback;
    const match = /^[ \t\n\v\f\r]*([+-]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?)/.exec(value);
    if (!match) return fallback;
    const n = Number(match[1]);
    return Number.isFinite(n) ? n : fallback;
}
function sectionName(line) {
    const text = line.replace(/^[ \t]+|[ \t]+$/g, '');
    if (text.length < 2 || !text.startsWith('[') || !text.endsWith(']')) return null;
    return lower(text.slice(1, -1).replace(/^[ \t]+|[ \t]+$/g, ''));
}
function readLines(text) {
    const raw = { main: /* @__PURE__ */ new Map(), ext: /* @__PURE__ */ new Map(), experimental: null, feedback: null };
    let inExt = false;
    for (const line of text.split(/[\r\n]+/)) {
        if (line === '') continue;
        if (line.startsWith('//')) {
            raw.experimental ??
                (raw.experimental = /^\/\/[ \t]*pm:experimental[ \t]+([^ \t][\s\S]*)$/.exec(line)?.[1] ?? null);
            raw.feedback ?? (raw.feedback = /^\/\/[ \t]*feedback:[ \t]*([\s\S]*?)[ \t]*$/.exec(line)?.[1] ?? null);
        }
        const section = sectionName(line);
        if (section !== null) {
            inExt = section === 'pm_ext';
            continue;
        }
        const delimiter = line.search(/[ =]/);
        if (delimiter <= 0) continue;
        const key = lower(line.slice(0, delimiter));
        const map = inExt ? raw.ext : raw.main;
        if (!map.has(key)) map.set(key, line.slice(delimiter + 1));
    }
    return raw;
}
function codeBlock(map, prefix) {
    const lines = [];
    for (let i = 1; i <= 99999; i += 1) {
        const line = map.get(prefix + i);
        if (line === void 0) break;
        lines.push(line);
    }
    return lines;
}
function pick(map, keys) {
    const wanted = new Set(keys);
    const picked = /* @__PURE__ */ new Map();
    for (const [key, value] of map) {
        if (wanted.has(key)) picked.set(key, value);
    }
    return picked;
}
function shaderPart(main, stage, version) {
    if (version <= 0) return { version: 0, code: [], passCount: null, passes: [] };
    const passCount = main.get(`${stage}_npasses`) ?? null;
    const count = engineInt(passCount ?? void 0, 1);
    const passes = [];
    for (let pass = 1; pass < Math.min(count, MAX_PASSES); pass += 1) {
        passes.push(codeBlock(main, `${stage}_pass${pass}_`));
    }
    return { version, code: codeBlock(main, `${stage}_`), passCount, passes };
}
export function parseMilk(text) {
    if (text.length > MAX_MILK_BYTES) throw new MilkError('preset is larger than 1 MiB');
    if (text.includes('\0')) throw new MilkError('preset contains a NUL byte');
    const { main, ext, experimental, feedback } = readLines(text);
    if (main.size === 0) throw new MilkError('no preset values found');
    const presetVersion = engineInt(main.get('milkdrop_preset_version'), 100);
    let warpVersion = 0;
    let compVersion = 0;
    if (presetVersion === 200) {
        warpVersion = engineInt(main.get('psversion'), 2);
        compVersion = warpVersion;
    } else if (presetVersion > 200) {
        warpVersion = engineInt(main.get('psversion_warp'), 2);
        compVersion = engineInt(main.get('psversion_comp'), 2);
    }
    const waveCode = /* @__PURE__ */ new Map();
    for (const prefix of WAVE_CODE_PREFIXES) {
        const lines = codeBlock(main, prefix);
        if (lines.length) waveCode.set(prefix, lines);
    }
    const extVersion = engineInt(ext.get('pm_ext_version'), 0);
    let layers = null;
    let audioTextures = false;
    let feedbackCount = 1;
    if (extVersion >= 1) {
        audioTextures = engineInt(ext.get('audio_tex'), 0) > 0;
        feedbackCount = Math.min(Math.max(engineInt(ext.get('feedback_count'), 1), 1), MAX_FEEDBACK);
        layers = new Map(
            [...ext].filter(
                ([key]) =>
                    !key.startsWith('//') &&
                    !key.startsWith(';') &&
                    !['pm_ext_version', 'audio_tex', 'feedback_count'].includes(key)
            )
        );
    }
    return {
        general: pick(main, GENERAL_KEYS),
        motion: pick(main, MOTION_KEYS),
        perFrameInit: codeBlock(main, 'per_frame_init_'),
        perFrame: codeBlock(main, 'per_frame_'),
        perPixel: codeBlock(main, 'per_pixel_'),
        waveValues: pick(main, WAVE_KEYS),
        waveCode,
        warp: shaderPart(main, 'warp', warpVersion),
        comp: shaderPart(main, 'comp', compVersion),
        ext: layers,
        extVersion: layers ? extVersion : 0,
        audioTextures,
        feedbackCount,
        experimental,
        feedback,
    };
}
export function samePresetParts(preset) {
    return { general: preset, motion: preset, waves: preset, warp: preset, comp: preset, ext: preset };
}
function stripComments(line, inComment) {
    let code = '';
    let open = inComment;
    for (let i = 0; i < line.length; i += 1) {
        const two = line.slice(i, i + 2);
        if (open) {
            if (two === '*/') {
                open = false;
                i += 1;
            }
        } else if (two === '//' || two === '\\\\') {
            break;
        } else if (two === '/*') {
            open = true;
            code += ' ';
            i += 1;
        } else {
            code += line[i];
        }
    }
    return { code, inComment: open };
}
export function equationStatements(lines) {
    let inComment = false;
    let depth = 0;
    const scanned = lines.map((line) => {
        const scan = stripComments(line.startsWith('`') ? line.slice(1) : line, inComment);
        inComment = scan.inComment;
        const code = scan.code.trim();
        for (const c of code) {
            if (c === '(' || c === '[') depth += 1;
            else if ((c === ')' || c === ']') && depth > 0) depth -= 1;
        }
        return { code, depth };
    });
    let joined = '';
    scanned.forEach(({ code, depth: openAtEnd }, i) => {
        if (!code) return;
        let separate = openAtEnd === 0 && !';(,+-*/%=&|^<>!?:{['.includes(code.slice(-1));
        if (separate) {
            const next = scanned.slice(i + 1).find((later) => later.code);
            separate = next !== void 0 && !')]},+*/%=&|^<>?:;'.includes(next.code.charAt(0));
        }
        joined += `${code}${separate ? ';' : ''} `;
    });
    const statements = [];
    let current = '';
    let level = 0;
    for (const c of joined) {
        if (c === '(' || c === '[') level += 1;
        else if ((c === ')' || c === ']') && level > 0) level -= 1;
        if (c === ';' && level === 0) {
            if (current.trim()) statements.push(current.trim());
            current = '';
        } else {
            current += c;
        }
    }
    if (current.trim()) statements.push(current.trim());
    return statements;
}
const TOKEN =
    /\s+|\$[xX][0-9a-fA-F]+|\$'[\s\S]'|\$[A-Za-z]+|(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?|[A-Za-z_][A-Za-z0-9_]*|\+=|-=|%=|\|=|&=|\/=|\*=|\^=|==|!=|<=|>=|&&|\|\||[\s\S]/g;
const ASSIGNMENTS = /* @__PURE__ */ new Set(['=', '+=', '-=', '%=', '|=', '&=', '/=', '*=', '^=']);
const IDENTIFIER = /^[A-Za-z_]/;
function analyze(source) {
    const texts = source.match(TOKEN) ?? [];
    const solid = texts.map((_, i) => i).filter((i) => !/^\s/.test(texts[i] ?? ''));
    const at = (k) => lower(texts[solid[k] ?? -1] ?? '');
    const tokens = texts.map((text) => ({ text, name: null }));
    const reads = /* @__PURE__ */ new Set();
    const writes = /* @__PURE__ */ new Set();
    const opening = (k, open, close) => {
        let level = 0;
        for (let j = k; j >= 0; j -= 1) {
            if (at(j) === close) level += 1;
            else if (at(j) === open) {
                level -= 1;
                if (level === 0) return j;
            }
        }
        return -1;
    };
    for (let k = 0; k < solid.length; k += 1) {
        const text = at(k);
        const next = at(k + 1);
        if (IDENTIFIER.test(text)) {
            if (text === 'gmem') {
                reads.add('gmegabuf');
            } else if (next === '(') {
                if (text === 'megabuf' || text === 'gmegabuf') reads.add(text);
                if (text === 'assign' && IDENTIFIER.test(at(k + 2))) writes.add(at(k + 2));
                if (text === 'memcpy' || text === 'memset') writes.add('megabuf').add('gmegabuf');
            } else {
                const token = tokens[solid[k] ?? -1];
                if (token) token.name = text;
                reads.add(text);
                if (next === '[') reads.add('megabuf');
            }
        } else if (ASSIGNMENTS.has(text) && k > 0) {
            const target = at(k - 1);
            if (IDENTIFIER.test(target)) {
                writes.add(target);
            } else if (target === ')') {
                const open = opening(k - 1, '(', ')');
                const call = open > 0 ? at(open - 1) : '';
                if (call === 'megabuf' || call === 'gmegabuf') {
                    writes.add(call);
                } else {
                    for (let j = Math.max(open, 0); j < k - 1; j += 1) {
                        if (IDENTIFIER.test(at(j)) && at(j + 1) !== '(') writes.add(at(j));
                    }
                }
            } else if (target === ']') {
                const open = opening(k - 1, '[', ']');
                writes.add(open > 0 && at(open - 1) === 'gmem' ? 'gmegabuf' : 'megabuf');
            }
        }
    }
    return { tokens, reads, writes };
}
function statementsOf(lines) {
    return equationStatements(lines).map(analyze);
}
const Q_VAR = /^q(?:[1-9]|[12]\d|3[0-2])$/;
const REG_VAR = /^reg\d\d$/;
const INPUTS = /* @__PURE__ */ new Set([
    'time',
    'fps',
    'frame',
    'progress',
    'bass',
    'mid',
    'treb',
    'bass_att',
    'mid_att',
    'treb_att',
    'meshx',
    'meshy',
    'pixelsx',
    'pixelsy',
    'aspectx',
    'aspecty',
]);
const OUTPUTS = /* @__PURE__ */ new Map([
    ['zoom', ['zoom', 1]],
    ['zoomexp', ['fzoomexponent', 1]],
    ['rot', ['rot', 0]],
    ['warp', ['warp', 1]],
    ['cx', ['cx', 0.5]],
    ['cy', ['cy', 0.5]],
    ['dx', ['dx', 0]],
    ['dy', ['dy', 0]],
    ['sx', ['sx', 1]],
    ['sy', ['sy', 1]],
    ['decay', ['fdecay', 0.98]],
    ['wave_a', ['fwavealpha', 0.8]],
    ['wave_r', ['wave_r', 1]],
    ['wave_g', ['wave_g', 1]],
    ['wave_b', ['wave_b', 1]],
    ['wave_x', ['wave_x', 0.5]],
    ['wave_y', ['wave_y', 0.5]],
    ['wave_mystery', ['fwaveparam', 0]],
    ['wave_mode', ['nwavemode', 0]],
    ['wave_usedots', ['bwavedots', 0]],
    ['wave_thick', ['bwavethick', 0]],
    ['wave_additive', ['badditivewaves', 0]],
    ['wave_brighten', ['bmaximizewavecolor', 1]],
    ['ob_size', ['ob_size', 0.01]],
    ['ob_r', ['ob_r', 0]],
    ['ob_g', ['ob_g', 0]],
    ['ob_b', ['ob_b', 0]],
    ['ob_a', ['ob_a', 0]],
    ['ib_size', ['ib_size', 0.01]],
    ['ib_r', ['ib_r', 0.25]],
    ['ib_g', ['ib_g', 0.25]],
    ['ib_b', ['ib_b', 0.25]],
    ['ib_a', ['ib_a', 0]],
    ['mv_x', ['nmotionvectorsx', 12]],
    ['mv_y', ['nmotionvectorsy', 9]],
    ['mv_dx', ['mv_dx', 0]],
    ['mv_dy', ['mv_dy', 0]],
    ['mv_l', ['mv_l', 0.9]],
    ['mv_r', ['mv_r', 1]],
    ['mv_g', ['mv_g', 1]],
    ['mv_b', ['mv_b', 1]],
    ['mv_a', ['mv_a', 0]],
    ['echo_zoom', ['fvideoechozoom', 2]],
    ['echo_alpha', ['fvideoechoalpha', 0]],
    ['echo_orient', ['nvideoechoorientation', 0]],
    ['darken_center', ['bdarkencenter', 0]],
    ['gamma', ['fgammaadj', 2]],
    ['wrap', ['btexwrap', 1]],
    ['invert', ['binvert', 0]],
    ['brighten', ['bbrighten', 0]],
    ['darken', ['bdarken', 0]],
    ['solarize', ['bsolarize', 0]],
    ['blur1_min', ['b1n', 0]],
    ['blur2_min', ['b2n', 0]],
    ['blur3_min', ['b3n', 0]],
    ['blur1_max', ['b1x', 1]],
    ['blur2_max', ['b2x', 1]],
    ['blur3_max', ['b3x', 1]],
    ['blur1_edge_darken', ['b1ed', 0.25]],
]);
const isShared = (name) => Q_VAR.test(name) || REG_VAR.test(name);
const isCarriable = (name) => isShared(name) || name === 'gmegabuf';
function shaderText(part) {
    return [part.code, ...part.passes]
        .map((block) => block.map((line) => (line.startsWith('`') ? line.slice(1) : line)).join('\n'))
        .join('\n')
        .replace(/\/\/[^\n]*|\/\*[\s\S]*?(?:\*\/|$)/g, ' ');
}
function layerCode(ext) {
    const blocks = /* @__PURE__ */ new Map();
    for (const [key, value] of ext ?? []) {
        const match = /^(.*_(?:shader|init|per_particle|per_frame)_)(\d+)$/.exec(key);
        const prefix = match?.[1];
        if (prefix === void 0) continue;
        const block = blocks.get(prefix) ?? [];
        block.push([Number(match?.[2]), value.startsWith('`') ? value.slice(1) : value]);
        blocks.set(prefix, block);
    }
    let shader = '';
    const equations = [];
    for (const [prefix, block] of blocks) {
        const lines = block.sort((a, b) => a[0] - b[0]).map(([, line]) => line);
        if (prefix.endsWith('_shader_'))
            shader += `
${lines.join('\n')}`;
        else equations.push(lines);
    }
    return { shader: shader.replace(/\/\/[^\n]*|\/\*[\s\S]*?(?:\*\/|$)/g, ' '), equations };
}
function addShaderRefs(shader, usage) {
    for (const [name] of shader.matchAll(/\bq(?:[1-9]|[12]\d|3[0-2])\b/g)) usage.refs.add(name);
    for (const match of shader.matchAll(/\b_q([a-h])\b/g)) {
        const first = ((match[1]?.charCodeAt(0) ?? 97) - 97) * 4;
        for (let i = 1; i <= 4; i += 1) {
            usage.refs.add(`q${first + i}`);
            usage.pinned.add(`q${first + i}`);
        }
    }
}
function addEquationRefs(blocks, usage) {
    for (const block of blocks) {
        for (const statement of statementsOf(block)) {
            for (const name of [...statement.reads, ...statement.writes]) {
                if (isCarriable(name)) usage.refs.add(name);
            }
        }
    }
}
export function slotUsage(preset, slot, usage) {
    const result = usage ?? { refs: /* @__PURE__ */ new Set(), pinned: /* @__PURE__ */ new Set() };
    if (slot === 'waves') {
        addEquationRefs(preset.waveCode.values(), result);
    } else if (slot === 'ext') {
        const code = layerCode(preset.ext);
        addShaderRefs(code.shader, result);
        addEquationRefs(code.equations, result);
    } else {
        addShaderRefs(shaderText(preset[slot]), result);
    }
    return result;
}
export function motionWrites(preset) {
    const writes = /* @__PURE__ */ new Set();
    for (const statement of statementsOf(preset.perFrameInit).concat(statementsOf(preset.perFrame))) {
        for (const name of statement.writes) {
            if (isCarriable(name)) writes.add(name);
        }
    }
    return writes;
}
function renameTokens(statement, names) {
    return statement.tokens.map((t) => (t.name !== null ? (names.get(t.name) ?? t.text) : t.text)).join('');
}
function carryVariables(parts) {
    const motion = parts.motion;
    const carry = { perFrameInit: [], perFrame: [], renames: /* @__PURE__ */ new Map() };
    const slotsOf = /* @__PURE__ */ new Map();
    for (const slot of ['warp', 'comp', 'waves', 'ext']) {
        const donor = parts[slot];
        if (!donor || donor === motion) continue;
        slotsOf.set(donor, [...(slotsOf.get(donor) ?? []), slot]);
    }
    if (slotsOf.size === 0) return carry;
    const motionStatements = [motion.perFrameInit, motion.perFrame, motion.perPixel].flatMap(statementsOf);
    const motionUses = new Set(motionStatements.flatMap((s) => [...s.reads, ...s.writes]).filter(isShared));
    const motionNames = new Set(motionStatements.flatMap((s) => s.tokens.map((t) => t.name ?? '')));
    if (parts.waves === motion) {
        for (const name of slotUsage(motion, 'waves').refs) motionUses.add(name);
    }
    const usages = /* @__PURE__ */ new Map();
    for (const [donor, slots] of slotsOf) {
        const usage = { refs: /* @__PURE__ */ new Set(), pinned: /* @__PURE__ */ new Set() };
        for (const slot of slots) slotUsage(donor, slot, usage);
        usages.set(donor, usage);
    }
    const allRefs = new Set([...usages.values()].flatMap((usage) => [...usage.refs]));
    const assigned = /* @__PURE__ */ new Set();
    let index = 0;
    for (const [donor, usage] of usages) {
        index += 1;
        const init = statementsOf(donor.perFrameInit);
        const frame = statementsOf(donor.perFrame);
        const all = init.concat(frame);
        const written = new Set(all.flatMap((s) => [...s.writes]));
        const needed = new Set([...usage.refs].filter((name) => written.has(name)));
        if (needed.size === 0) continue;
        const elsewhere = new Set([...usages].flatMap(([other, u]) => (other === donor ? [] : [...u.refs])));
        const ownNames = new Set(all.flatMap((s) => [...s.reads, ...s.writes]));
        const shared = /* @__PURE__ */ new Map();
        const skipped = /* @__PURE__ */ new Set();
        for (const name of needed) {
            if (name === 'gmegabuf') continue;
            if (!motionUses.has(name) && !assigned.has(name) && !elsewhere.has(name)) {
                shared.set(name, name);
                assigned.add(name);
                continue;
            }
            const free = usage.pinned.has(name)
                ? void 0
                : freeVariable(name, [motionUses, assigned, allRefs, ownNames]);
            if (free === void 0) {
                skipped.add(name);
            } else {
                shared.set(name, free);
                assigned.add(free);
            }
        }
        for (const name of skipped) needed.delete(name);
        if (needed.size === 0) continue;
        const included = /* @__PURE__ */ new Set();
        const wanted = new Set(needed);
        for (let grew = true; grew;) {
            grew = false;
            for (const statement of all) {
                if (included.has(statement) || ![...statement.writes].some((name) => wanted.has(name))) continue;
                included.add(statement);
                grew = true;
                for (const name of statement.reads) {
                    if (!skipped.has(name)) wanted.add(name);
                }
            }
        }
        let prefix = `m${index}_`;
        while ([...motionNames].some((name) => name.startsWith(prefix))) prefix = `m${prefix}`;
        const names = new Map(shared);
        const outputs = /* @__PURE__ */ new Set();
        const temporaries = /* @__PURE__ */ new Set();
        const includedWrites = new Set([...included].flatMap((s) => [...s.writes]));
        for (const statement of included) {
            for (const { name } of statement.tokens) {
                if (name === null || names.has(name) || INPUTS.has(name) || name.startsWith('pm_')) continue;
                if (skipped.has(name) && !includedWrites.has(name)) continue;
                names.set(name, prefix + name);
                if (OUTPUTS.has(name)) outputs.add(name);
                else if (Q_VAR.test(name)) temporaries.add(name);
            }
        }
        const restored = [...outputs].map((name) => {
            const [key, fallback] = OUTPUTS.get(name) ?? ['', 0];
            const value = engineFloat(donor.general.get(key) ?? donor.motion.get(key), fallback);
            return `${prefix}${name} = ${formatNumber(value)};`;
        });
        carry.perFrameInit.push(...restored);
        carry.perFrame.push(...restored);
        for (const statement of init) {
            if (included.has(statement)) carry.perFrameInit.push(`${renameTokens(statement, names)};`);
        }
        const reset = [...temporaries].filter((name) => frame.some((s) => included.has(s) && s.writes.has(name)));
        for (const name of reset) {
            carry.perFrameInit.push(`${prefix}${name}_0 = ${prefix}${name};`);
            carry.perFrame.push(`${prefix}${name} = ${prefix}${name}_0;`);
        }
        for (const statement of frame) {
            if (included.has(statement)) carry.perFrame.push(`${renameTokens(statement, names)};`);
        }
        const moved = new Map([...shared].filter(([from, to]) => from !== to));
        if (moved.size) carry.renames.set(donor, moved);
    }
    return carry;
}
const Q_NAMES = Array.from({ length: 32 }, (_, i) => `q${32 - i}`);
const REG_NAMES = Array.from({ length: 100 }, (_, i) => `reg${String(99 - i).padStart(2, '0')}`);
function freeVariable(name, taken) {
    return (Q_VAR.test(name) ? Q_NAMES : REG_NAMES).find((candidate) => !taken.some((set) => set.has(candidate)));
}
function renameShared(lines, names) {
    if (!names) return [...lines];
    return lines.map((line) => line.replace(/\b(?:q\d{1,2}|reg\d\d)\b/gi, (word) => names.get(lower(word)) ?? word));
}
function renameShader(part, names) {
    return {
        ...part,
        code: renameShared(part.code, names),
        passes: part.passes.map((pass) => renameShared(pass, names)),
    };
}
function appendEquations(own, carried) {
    if (carried.length === 0) return [...own];
    let inComment = false;
    let hasCode = false;
    for (const line of own) {
        const scan = stripComments(line, inComment);
        inComment = scan.inComment;
        hasCode || (hasCode = scan.code.replace(/`/g, '').trim() !== '');
    }
    const separator = [...(inComment ? ['*/'] : []), ...(hasCode ? [';'] : [])];
    return [...own, ...separator, ...carried];
}
function shaderNeeds(parts) {
    let audioTextures = parts.ext?.audioTextures ?? false;
    let feedbackCount = parts.ext?.feedbackCount ?? 1;
    for (const stage of ['warp', 'comp']) {
        const donor = parts[stage];
        const code = shaderText(donor[stage]);
        if (donor.audioTextures && /\bsampler_(?:[a-z]{2}_)?pm_(?:fft|wave|history)\b/i.test(code)) {
            audioTextures = true;
        }
        if (donor.feedbackCount > 1 && (/pm_fb\d/i.test(code) || /\bret[123]\b/.test(code))) {
            feedbackCount = Math.max(feedbackCount, donor.feedbackCount);
        }
    }
    return { audioTextures, feedbackCount };
}
function emit(lines, map) {
    for (const [key, value] of map) lines.push(`${SPELLING.get(key) ?? key}=${value}`);
}
function emitBlock(lines, prefix, block) {
    block.forEach((line, i) => lines.push(`${prefix}${i + 1}=${line}`));
}
function emitShader(lines, stage, part) {
    if (part.version <= 0) return;
    if (part.passCount !== null) lines.push(`${stage}_nPasses=${part.passCount}`);
    emitBlock(lines, `${stage}_`, part.code);
    part.passes.forEach((pass, i) => emitBlock(lines, `${stage}_pass${i + 1}_`, pass));
}
function comment(text) {
    const clean = text.replace(/[\u0000-\u001f\u007f]+/g, ' ').trim();
    return /^(?:pm:experimental|feedback:)/.test(clean) ? `// | ${clean}` : `// ${clean}`;
}
export function composeMilk(parts, { comments = [] } = {}) {
    const carry = carryVariables(parts);
    const names = (donor) => carry.renames.get(donor);
    const warp = renameShader(parts.warp.warp, names(parts.warp));
    const comp = renameShader(parts.comp.comp, names(parts.comp));
    const experimental = parts.warp.experimental ?? parts.comp.experimental;
    const feedback = parts.warp.feedback ?? parts.general.feedback;
    const lines = comments.map(comment);
    if (experimental !== null) lines.push(`// pm:experimental ${experimental}`);
    if (feedback !== null) lines.push(`// feedback: ${feedback}`);
    lines.push(
        'MILKDROP_PRESET_VERSION=201',
        `PSVERSION=${Math.max(warp.version, comp.version)}`,
        `PSVERSION_WARP=${warp.version}`,
        `PSVERSION_COMP=${comp.version}`,
        '[preset00]'
    );
    emit(lines, parts.general.general);
    emit(lines, parts.motion.motion);
    emitBlock(lines, 'per_frame_init_', appendEquations(parts.motion.perFrameInit, carry.perFrameInit));
    emitBlock(lines, 'per_frame_', appendEquations(parts.motion.perFrame, carry.perFrame));
    emitBlock(lines, 'per_pixel_', parts.motion.perPixel);
    emit(lines, parts.waves.waveValues);
    for (const [prefix, block] of parts.waves.waveCode) {
        emitBlock(lines, prefix, renameShared(block, names(parts.waves)));
    }
    emitShader(lines, 'warp', warp);
    emitShader(lines, 'comp', comp);
    const { audioTextures, feedbackCount } = shaderNeeds(parts);
    const layers = parts.ext?.ext;
    if (layers || audioTextures || feedbackCount > 1) {
        lines.push('[pm_ext]', `pm_ext_version=${parts.ext?.extVersion || 1}`);
        if (audioTextures) lines.push('audio_tex=1');
        if (feedbackCount > 1) lines.push(`feedback_count=${feedbackCount}`);
        const renames = parts.ext ? names(parts.ext) : void 0;
        for (const [key, value] of layers ?? []) {
            const isCode = /_(?:shader|init|per_particle|per_frame)_\d+$/.test(key);
            lines.push(`${key}=${isCode ? (renameShared([value], renames)[0] ?? value) : value}`);
        }
    }
    const text = `${lines.join('\n')}
`;
    if (text.length > MAX_MILK_BYTES) throw new MilkError('composed preset is larger than 1 MiB');
    return text;
}
function formatNumber(value) {
    return String(Math.round(value * 1e5) / 1e5);
}
const MUTATIONS = /* @__PURE__ */ new Map([
    ['fdecay', ['add', 0.04, 0.85, 1]],
    ['fgammaadj', ['scale', 0.3, 1, 3]],
    ['fvideoechozoom', ['scale', 0.3, 0.6, 2.5]],
    ['fvideoechoalpha', ['add', 0.25, 0, 0.7]],
    ['nvideoechoorientation', ['choose', 4]],
    ['bbrighten', ['flip', 0.05]],
    ['bdarken', ['flip', 0.1]],
    ['bsolarize', ['flip', 0.05]],
    ['binvert', ['flip', 0.05]],
    ['nwavemode', ['choose', 8]],
    ['badditivewaves', ['flip', 0.2]],
    ['bwavedots', ['flip', 0.2]],
    ['bwavethick', ['flip', 0.2]],
    ['bmaximizewavecolor', ['flip', 0.15]],
    ['fwavealpha', ['scale', 0.6, 0.1, 4]],
    ['fwavescale', ['scale', 0.6, 0.2, 3]],
    ['fwavesmoothing', ['add', 0.25, 0, 0.9]],
    ['fwaveparam', ['add', 0.5, -1, 1]],
    ['wave_x', ['add', 0.2, 0.15, 0.85]],
    ['wave_y', ['add', 0.2, 0.15, 0.85]],
    ['nmotionvectorsx', ['scale', 0.6, 0, 48]],
    ['nmotionvectorsy', ['scale', 0.6, 0, 36]],
    ['mv_l', ['scale', 0.6, 0, 3]],
    ['mv_a', ['add', 0.3, 0, 1]],
    ['bdarkencenter', ['flip', 0.15]],
    ['btexwrap', ['flip', 0.1]],
    ['ob_size', ['add', 0.02, 0, 0.08]],
    ['ob_a', ['add', 0.3, 0, 1]],
    ['ib_size', ['add', 0.02, 0, 0.08]],
    ['ib_a', ['add', 0.3, 0, 1]],
    ['zoom', ['add', 0.04, 0.9, 1.12]],
    ['rot', ['add', 0.06, -0.15, 0.15]],
    ['cx', ['add', 0.15, 0.25, 0.75]],
    ['cy', ['add', 0.15, 0.25, 0.75]],
    ['dx', ['add', 0.015, -0.03, 0.03]],
    ['dy', ['add', 0.015, -0.03, 0.03]],
    ['warp', ['add', 0.8, 0, 3]],
    ['sx', ['add', 0.03, 0.93, 1.07]],
    ['sy', ['add', 0.03, 0.93, 1.07]],
    ['fzoomexponent', ['scale', 0.6, 0.3, 3]],
    ['fwarpanimspeed', ['scale', 0.8, 0.3, 3]],
    ['fwarpscale', ['scale', 0.8, 0.3, 5]],
]);
const HEADER_COLOURS = [
    ['wave_r', 'wave_g', 'wave_b'],
    ['ob_r', 'ob_g', 'ob_b'],
    ['ib_r', 'ib_g', 'ib_b'],
    ['mv_r', 'mv_g', 'mv_b'],
];
function mutateValues(map, random, amount) {
    for (const [key, text] of map) {
        const mutation = MUTATIONS.get(key);
        if (!mutation) continue;
        const roll = random() * 2 - 1;
        const chance = random();
        const value = engineFloat(text, Number.NaN);
        if (Number.isNaN(value)) continue;
        if (mutation[0] === 'flip') {
            if (chance < mutation[1] * amount) map.set(key, value > 0 ? '0' : '1');
        } else if (mutation[0] === 'choose') {
            if (chance < 0.4 * amount) map.set(key, String(Math.floor((roll * 0.5 + 0.5) * mutation[1]) % mutation[1]));
        } else {
            const [kind, spread, lowest, highest] = mutation;
            const moved = kind === 'add' ? value + roll * spread * amount : value * Math.exp(roll * spread * amount);
            const clamped = Math.min(Math.max(moved, Math.min(lowest, value)), Math.max(highest, value));
            map.set(key, formatNumber(clamped));
        }
    }
}
function toHsv(r, g, b) {
    const max = Math.max(r, g, b);
    const range = max - Math.min(r, g, b);
    let h = 0;
    if (range > 0) {
        if (max === r) h = (g - b) / range;
        else if (max === g) h = (b - r) / range + 2;
        else h = (r - g) / range + 4;
    }
    return [(((h / 6) % 1) + 1) % 1, max > 0 ? range / max : 0, max];
}
function fromHsv(h, s, v) {
    const channel = (n) => {
        const k = (n + h * 6) % 6;
        return v - v * s * Math.max(0, Math.min(k, 4 - k, 1));
    };
    return [channel(5), channel(3), channel(1)];
}
function mutateColour(map, keys, hue, random, amount) {
    const saturation = random() * 2 - 1;
    const brightness = random() * 2 - 1;
    const [r, g, b] = keys.map((key) => engineFloat(map.get(key), Number.NaN));
    if (r === void 0 || g === void 0 || b === void 0 || Number.isNaN(r + g + b)) return;
    const [h, s, v] = toHsv(r, g, b);
    const turned = fromHsv(
        (h + hue + 1) % 1,
        Math.min(Math.max(s + saturation * 0.3 * amount, 0), 1),
        Math.min(Math.max(v * (1 + brightness * 0.2 * amount), 0), Math.max(v, 1))
    );
    keys.forEach((key, i) => map.set(key, formatNumber(turned[i] ?? 0)));
}
function mutateConstants(lines, random, amount) {
    let inComment = false;
    return lines.map((line) => {
        const scan = stripComments(line, inComment);
        const wasInComment = inComment;
        inComment = scan.inComment;
        if (wasInComment || /\/\*/.test(line)) return line;
        const end = line.search(/\/\/|\\\\/);
        const code = end < 0 ? line : line.slice(0, end);
        const rest = end < 0 ? '' : line.slice(end);
        return (
            code.replace(/(?<![\w.$])(?:\d+\.\d*|\.\d+)(?![\w.])/g, (literal) => {
                const roll = random() * 2 - 1;
                const chance = random();
                const value = Number(literal);
                const turns = value / Math.PI;
                const isPi = value > 3 && Math.abs(turns - Math.round(turns * 2) / 2) < 2e-3;
                if (chance >= 0.5 * amount || value === 0 || isPi) return literal;
                return formatNumber(value * (1 + roll * 0.3 * amount));
            }) + rest
        );
    });
}
export function mutateMilk(preset, amount, seed) {
    const strength = Math.min(Math.max(Number.isFinite(amount) ? amount : 0, 0), 1);
    const result = {
        ...preset,
        general: new Map(preset.general),
        motion: new Map(preset.motion),
        waveValues: new Map(preset.waveValues),
    };
    if (strength === 0) return result;
    const random = createRandom(seed);
    mutateValues(result.general, random, strength);
    mutateValues(result.motion, random, strength);
    const hue = (random() - 0.5) * strength;
    for (const keys of HEADER_COLOURS) mutateColour(result.general, keys, hue, random, strength);
    for (let i = 0; i < CUSTOM_COUNT; i += 1) {
        const wave = `wavecode_${i}_`;
        const shape = `shapecode_${i}_`;
        for (const keys of [
            [`${wave}r`, `${wave}g`, `${wave}b`],
            [`${shape}r`, `${shape}g`, `${shape}b`],
            [`${shape}r2`, `${shape}g2`, `${shape}b2`],
            [`${shape}border_r`, `${shape}border_g`, `${shape}border_b`],
        ]) {
            mutateColour(result.waveValues, keys, hue, random, strength);
        }
    }
    result.perFrame = mutateConstants(preset.perFrame, random, strength);
    result.perPixel = mutateConstants(preset.perPixel, random, strength);
    return result;
}
