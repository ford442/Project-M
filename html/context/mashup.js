// GENERATED from mashup.ts by scripts/build_html_ts.mjs — do not edit.
// Edit the .ts, then run `npm run build:html` (CI: npm run check:html-build).
import { createCorpusLoader, createDonorLoader, createMashupSession } from '../projectm-mashup-session.js';
import { resolveFlashLimit } from '../projectm-context-config.js';
import { createLogger } from '../projectm-log.js';
const logger = createLogger('context/mashup');
const VFS_STEM = '/presets/mashup_ctx';
let sessions = 0;
export function createContextMashups({ context, options, corpusUrl, wantedFlashLimit }) {
    const vfsPrefix = `${VFS_STEM}${(sessions += 1)}_`;
    const corpora = /* @__PURE__ */ new Map();
    let session = null;
    let sessionKey = '';
    let bases;
    let currentCorpus = String(corpusUrl);
    const setGenerated = (generated) => {
        context.flashLimitForced = generated;
        const wanted = wantedFlashLimit() ?? resolveFlashLimit(options);
        context.transport?.setFlashLimit(generated || !!wanted?.enabled, wanted?.threshold);
    };
    const make = () => {
        let donors = null;
        return createMashupSession({
            getTransport: () => context.transport,
            loadCorpus: () => {
                let load = corpora.get(currentCorpus);
                if (!load) corpora.set(currentCorpus, (load = createCorpusLoader(currentCorpus)));
                return load();
            },
            loadDonor: (entry) => (donors ?? (donors = createDonorLoader(bases ? { bases } : {})))(entry),
            setGenerated,
            status: (message) => logger.log(message),
            isHidden: () => options.documentRef?.visibilityState === 'hidden',
            vfsPrefix,
        });
    };
    const stopListening = context.on('preset-changed', (detail) => {
        const path = detail?.path;
        if (!path || (path.startsWith(VFS_STEM) && !path.startsWith(vfsPrefix))) return;
        session?.presetSwitched(path);
    });
    return {
        async mashup({ seed, recipe, corpusUrl: url, presetBases } = {}) {
            const key = String(url ?? corpusUrl);
            if (!session || key !== sessionKey || presetBases !== bases) {
                session?.cancel();
                sessionKey = currentCorpus = key;
                bases = presetBases;
                session = make();
            }
            const outcome = recipe ? await session.open(recipe, { check: true }) : await session.mashup(seed);
            return outcome === 'shown' ? session.record() : null;
        },
        dispose() {
            session?.cancel();
            session = null;
            context.flashLimitForced = false;
            stopListening();
        },
    };
}
