#include "mmdc_motion.h"
#include "mmdc_common.h"

static int cmpBK(const void *a, const void *b) { uint32_t fa = ((const VmdBoneKey *)a)->frame, fb = ((const VmdBoneKey *)b)->frame; return fa < fb ? -1 : (fa > fb ? 1 : 0); }
static int cmpMK(const void *a, const void *b) { uint32_t fa = ((const VmdMorphKey *)a)->frame, fb = ((const VmdMorphKey *)b)->frame; return fa < fb ? -1 : (fa > fb ? 1 : 0); }
static int cmpIK(const void *a, const void *b) { uint32_t fa = ((const MotionIkKey *)a)->frame, fb = ((const MotionIkKey *)b)->frame; return fa < fb ? -1 : (fa > fb ? 1 : 0); }

void motion_init(MotionPlayer *mp, const PmxModel *m) { memset(mp, 0, sizeof *mp); mp->model = m; }
void motion_clear(MotionPlayer *mp) {
    for (int i = 0; i < mp->boneTrackCount; ++i) free(mp->boneTracks[i].keys); free(mp->boneTracks); mp->boneTracks = NULL; mp->boneTrackCount = mp->boneCap = 0;
    for (int i = 0; i < mp->morphTrackCount; ++i) free(mp->morphTracks[i].keys); free(mp->morphTracks); mp->morphTracks = NULL; mp->morphTrackCount = mp->morphCap = 0;
    for (int i = 0; i < mp->ikTrackCount; ++i) free(mp->ikTracks[i].keys); free(mp->ikTracks); mp->ikTracks = NULL; mp->ikTrackCount = mp->ikCap = 0;
    mp->maxFrame = 0; mp->loadedAny = 0;
}
void motion_free(MotionPlayer *mp) { motion_clear(mp); }

static int findBone(const PmxModel *m, const char *name) {
    for (int i = 0; i < m->boneCount; ++i) if (strcmp(m->bones[i].name, name) == 0 || (m->bones[i].nameEn[0] && strcmp(m->bones[i].nameEn, name) == 0)) return i;
    return -1;
}
static int findMorph(const PmxModel *m, const char *name) {
    for (int i = 0; i < m->morphCount; ++i) if (strcmp(m->morphs[i].name, name) == 0 || (m->morphs[i].nameEn[0] && strcmp(m->morphs[i].nameEn, name) == 0)) return i;
    return -1;
}
static int findSlotBone(MotionPlayer *mp, int bone) { for (int i = 0; i < mp->boneTrackCount; ++i) if (mp->boneTracks[i].bone == bone) return i; return -1; }
static int findSlotMorph(MotionPlayer *mp, int morph) { for (int i = 0; i < mp->morphTrackCount; ++i) if (mp->morphTracks[i].morph == morph) return i; return -1; }
static int findSlotIk(MotionPlayer *mp, int bone) { for (int i = 0; i < mp->ikTrackCount; ++i) if (mp->ikTracks[i].ikBone == bone) return i; return -1; }

int motion_load(MotionPlayer *mp, const wchar_t *path, char *info, size_t infoCap, char *err, size_t errCap) {
    VmdMotion vm; if (!vmd_load(&vm, path, err, errCap)) return 0;
    int matchedBoneTracks = 0, matchedMorphTracks = 0;
    for (int i = 0; i < vm.boneTrackCount; ++i) {
        VmdBoneTrack *tr = &vm.boneTracks[i]; int bone = findBone(mp->model, tr->name); if (bone < 0) continue;
        int slot = findSlotBone(mp, bone);
        if (slot < 0) { MotionBoneTrack nt; memset(&nt, 0, sizeof nt); nt.bone = bone; MC_PUSH(mp->boneTracks, mp->boneTrackCount, mp->boneCap, nt, MotionBoneTrack); slot = mp->boneTrackCount - 1; }
        MotionBoneTrack *dst = &mp->boneTracks[slot];
        for (int k = 0; k < tr->count; ++k) MC_PUSH(dst->keys, dst->count, dst->cap, tr->keys[k], VmdBoneKey);
        qsort(dst->keys, (size_t)dst->count, sizeof(VmdBoneKey), cmpBK); matchedBoneTracks++;
    }
    for (int i = 0; i < vm.morphTrackCount; ++i) {
        VmdMorphTrack *tr = &vm.morphTracks[i]; int morph = findMorph(mp->model, tr->name); if (morph < 0) continue;
        if (mp->model->morphs[morph].type != 1 && mp->model->morphs[morph].type != 8) continue;
        int slot = findSlotMorph(mp, morph);
        if (slot < 0) { MotionMorphTrack nt; memset(&nt, 0, sizeof nt); nt.morph = morph; MC_PUSH(mp->morphTracks, mp->morphTrackCount, mp->morphCap, nt, MotionMorphTrack); slot = mp->morphTrackCount - 1; }
        MotionMorphTrack *dst = &mp->morphTracks[slot];
        for (int k = 0; k < tr->count; ++k) MC_PUSH(dst->keys, dst->count, dst->cap, tr->keys[k], VmdMorphKey);
        qsort(dst->keys, (size_t)dst->count, sizeof(VmdMorphKey), cmpMK); matchedMorphTracks++;
    }
    for (int i = 0; i < vm.ikCount; ++i) {
        VmdIkState *ik = &vm.ikStates[i]; int bone = findBone(mp->model, ik->boneName); if (bone < 0 || !mp->model->bones[bone].hasIk) continue;
        int slot = findSlotIk(mp, bone);
        if (slot < 0) { MotionIkTrack nt; memset(&nt, 0, sizeof nt); nt.ikBone = bone; MC_PUSH(mp->ikTracks, mp->ikTrackCount, mp->ikCap, nt, MotionIkTrack); slot = mp->ikTrackCount - 1; }
        MotionIkTrack *dst = &mp->ikTracks[slot]; MotionIkKey key; key.frame = ik->frame; key.enabled = ik->enabled;
        MC_PUSH(dst->keys, dst->count, dst->cap, key, MotionIkKey);
    }
    for (int i = 0; i < mp->ikTrackCount; ++i) qsort(mp->ikTracks[i].keys, (size_t)mp->ikTracks[i].count, sizeof(MotionIkKey), cmpIK);
    if (vm.maxFrame > mp->maxFrame) mp->maxFrame = vm.maxFrame; mp->loadedAny = 1;
    if (info && infoCap) {
        char *up = mc_wcs_to_utf8(path);
        _snprintf(info, infoCap, "  %s: model=\"%s\" frames 0..%u (%.1fs) | bone tracks matched %d/%d (%d keys), morph matched %d/%d (%d keys), IK bones %d, camera %d, light %d, property frames %d",
            up, vm.modelName, vm.maxFrame, vm.maxFrame / 30.0f, matchedBoneTracks, vm.boneTrackCount, vm.boneKeyCount, matchedMorphTracks, vm.morphTrackCount, vm.morphKeyCount, mp->ikTrackCount, vm.cameraKeyCount, vm.lightKeyCount, vm.propertyKeyCount);
        free(up);
    }
    vmd_free(&vm); return 1;
}
float motion_duration(const MotionPlayer *mp) { return mp->maxFrame > 0 ? mp->maxFrame / 30.0f : 0.0f; }

static void sampleBoneKeys(const VmdBoneKey *keys, int count, float frame, Vec3 *oT, Quat *oR) {
    if (!count) { *oT = v3_zero(); *oR = q_ident(); return; }
    if (frame <= keys[0].frame) { *oT = keys[0].translation; *oR = keys[0].rotation; return; }
    if (frame >= keys[count - 1].frame) { *oT = keys[count - 1].translation; *oR = keys[count - 1].rotation; return; }
    int lo = 0, hi = count - 1; while (hi - lo > 1) { int mid = (lo + hi) >> 1; if (keys[mid].frame <= frame) lo = mid; else hi = mid; }
    const VmdBoneKey *k0 = &keys[lo], *k1 = &keys[hi]; float span = (float)(k1->frame - k0->frame), u = span > 0 ? (frame - k0->frame) / span : 0;
    float ex = vmd_ease(&k1->cx, u), ey = vmd_ease(&k1->cy, u), ez = vmd_ease(&k1->cz, u), er = vmd_ease(&k1->cr, u);
    oT->x = k0->translation.x + (k1->translation.x - k0->translation.x) * ex; oT->y = k0->translation.y + (k1->translation.y - k0->translation.y) * ey; oT->z = k0->translation.z + (k1->translation.z - k0->translation.z) * ez;
    *oR = q_slerp(k0->rotation, k1->rotation, er);
}
static float sampleMorphKeys(const VmdMorphKey *keys, int count, float frame) {
    if (!count) return 0; if (frame <= keys[0].frame) return keys[0].weight; if (frame >= keys[count - 1].frame) return keys[count - 1].weight;
    int lo = 0, hi = count - 1; while (hi - lo > 1) { int mid = (lo + hi) >> 1; if (keys[mid].frame <= frame) lo = mid; else hi = mid; }
    float span = (float)(keys[hi].frame - keys[lo].frame), u = span > 0 ? (frame - keys[lo].frame) / span : 0;
    return keys[lo].weight + (keys[hi].weight - keys[lo].weight) * u;
}
void motion_apply_bones(const MotionPlayer *mp, float frame, Rig *rig) {
    for (int i = 0; i < mp->boneTrackCount; ++i) { const MotionBoneTrack *tr = &mp->boneTracks[i]; Vec3 t; Quat q; sampleBoneKeys(tr->keys, tr->count, frame, &t, &q); rig_set_local_translation(rig, tr->bone, t); rig_set_local_rotation(rig, tr->bone, q); }
    for (int i = 0; i < mp->ikTrackCount; ++i) {
        const MotionIkTrack *tr = &mp->ikTracks[i]; int en = 1; int lo = -1;
        for (int k = 0; k < tr->count; ++k) if ((float)tr->keys[k].frame <= frame) lo = k; else break;
        if (lo >= 0) en = tr->keys[lo].enabled;
        rig_set_ik_enabled(rig, tr->ikBone, en);
    }
}
void motion_sample_morphs(const MotionPlayer *mp, float frame, float *weights, int weightCount) {
    for (int i = 0; i < weightCount; ++i) weights[i] = 0;
    for (int i = 0; i < mp->morphTrackCount; ++i) { const MotionMorphTrack *tr = &mp->morphTracks[i]; if (tr->morph < 0 || tr->morph >= weightCount) continue; float w = sampleMorphKeys(tr->keys, tr->count, frame); weights[tr->morph] = mc_clampf(w, 0.0f, 1.0f); }
}
