// context/mashup.ts
//
// ProjectMContext.mashup(): a new preset mixed from the parts of others, checked
// before it is kept (docs/MASHUP.md). Loaded on demand, so a host that never
// asks does not fetch the mash-up modules. It keeps no state of its own: the
// session lives in what createContextMashups() returns, which the context owns.

import {
    createCorpusLoader,
    createDonorLoader,
    createMashupSession,
    type MashupSession,
} from '../projectm-mashup-session.js';
import { resolveFlashLimit } from '../projectm-context-config.js';
import { createLogger } from '../projectm-log.js';
import type { ProjectMContextControls } from './controls.js';
import type { ProjectMMashup, ProjectMMashupOptions, ProjectMResolvedContextOptions } from '@projectm/types/context';

const logger = createLogger('context/mashup');

/** Every session's files get their own names: two contexts may share a Module. */
const VFS_STEM = '/presets/mashup_ctx';
let sessions = 0;

export interface ContextMashupHost {
    context: ProjectMContextControls;
    options: ProjectMResolvedContextOptions;
    /** Where mashup_corpus.json is when the call does not say. */
    corpusUrl: URL;
    /** The flash limit the host itself last asked for, or null. */
    wantedFlashLimit: () => { enabled: boolean; threshold: number | undefined } | null;
}

export interface ContextMashups {
    mashup(options: ProjectMMashupOptions): Promise<ProjectMMashup | null>;
    dispose(): void;
}

export function createContextMashups({
    context,
    options,
    corpusUrl,
    wantedFlashLimit,
}: ContextMashupHost): ContextMashups {
    const vfsPrefix = `${VFS_STEM}${(sessions += 1)}_`;
    const corpora = new Map<string, ReturnType<typeof createCorpusLoader>>();
    let session: MashupSession | null = null;
    let sessionKey = '';
    let bases: ProjectMMashupOptions['presetBases'];
    let currentCorpus = String(corpusUrl);

    /** The limiter is on while a generated preset is up, whatever the host asked. */
    const setGenerated = (generated: boolean) => {
        context.flashLimitForced = generated;
        const wanted = wantedFlashLimit() ?? resolveFlashLimit(options);
        context.transport?.setFlashLimit(generated || !!wanted?.enabled, wanted?.threshold);
    };

    const make = (): MashupSession => {
        let donors: ReturnType<typeof createDonorLoader> | null = null;
        return createMashupSession({
            getTransport: () => context.transport,
            loadCorpus: () => {
                let load = corpora.get(currentCorpus);
                if (!load) corpora.set(currentCorpus, (load = createCorpusLoader(currentCorpus)));
                return load();
            },
            loadDonor: (entry) => (donors ??= createDonorLoader(bases ? { bases } : {}))(entry),
            setGenerated,
            status: (message) => logger.log(message),
            isHidden: () => options.documentRef?.visibilityState === 'hidden',
            vfsPrefix,
        });
    };

    const stopListening = context.on('preset-changed', (detail: { path?: string }) => {
        const path = detail?.path;
        // Another context's mash-up is not a switch of this engine.
        if (!path || (path.startsWith(VFS_STEM) && !path.startsWith(vfsPrefix))) return;
        session?.presetSwitched(path);
    });

    return {
        async mashup({ seed, recipe, corpusUrl: url, presetBases } = {}) {
            const key = String(url ?? corpusUrl);
            // Another collection, or other places to fetch it from: start afresh.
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
