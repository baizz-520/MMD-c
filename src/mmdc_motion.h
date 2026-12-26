#ifndef MMDC_MOTION_H
#define MMDC_MOTION_H
#include "mmdc_rig.h"
#include "mmdc_vmd.h"

typedef struct MotionBoneTrack { int bone; VmdBoneKey *keys; int count, cap; } MotionBoneTrack;
typedef struct MotionMorphTrack { int morph; VmdMorphKey *keys; int count, cap; } MotionMorphTrack;
typedef struct MotionIkKey { uint32_t frame; int enabled; } MotionIkKey;
typedef struct MotionIkTrack { int ikBone; MotionIkKey *keys; int count, cap; } MotionIkTrack;
typedef struct MotionPlayer {
    const PmxModel *model;
    MotionBoneTrack *boneTracks; int boneTrackCount, boneCap;
    MotionMorphTrack *morphTracks; int morphTrackCount, morphCap;
    MotionIkTrack *ikTracks; int ikTrackCount, ikCap;
    uint32_t maxFrame; int loadedAny;
} MotionPlayer;

void motion_init(MotionPlayer *mp, const PmxModel *m);
void motion_clear(MotionPlayer *mp);
void motion_free(MotionPlayer *mp);
int motion_load(MotionPlayer *mp, const wchar_t *path, char *info, size_t infoCap, char *err, size_t errCap);
float motion_duration(const MotionPlayer *mp);
void motion_apply_bones(const MotionPlayer *mp, float frame, Rig *rig);
void motion_sample_morphs(const MotionPlayer *mp, float frame, float *weights, int weightCount);
#endif
