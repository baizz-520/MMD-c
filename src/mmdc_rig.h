#ifndef MMDC_RIG_H
#define MMDC_RIG_H
#include "mmdc_pmx.h"

typedef struct Rig {
    const PmxModel *model;
    int n;
    int *order; int orderCount;
    int *ikBones; int ikCount;
    Quat *localRot, *grantRot, *finalLocalRot, *globalRot;
    Vec3 *localTrans, *globalPos;
    uint8_t *ikEnabled;
} Rig;

void rig_init(Rig *r, const PmxModel *m);
void rig_free(Rig *r);
void rig_reset(Rig *r);
void rig_set_local_rotation(Rig *r, int bone, Quat q);
void rig_set_local_translation(Rig *r, int bone, Vec3 t);
void rig_set_ik_enabled(Rig *r, int ikBone, int enabled);
int rig_ik_enabled(const Rig *r, int ikBone);
void rig_recompute(Rig *r);
void rig_solve_fk(Rig *r);
void rig_solve_ik(Rig *r);
void rig_update(Rig *r);
float rig_ik_error(const Rig *r, int ikBone);
int rig_find_bone(const Rig *r, const char *name);
void rig_set_global_pose(Rig *r, int bone, Vec3 globalPos, Quat globalRot);
#endif
