#ifndef MMDC_ANIMATOR_H
#define MMDC_ANIMATOR_H
#include "mmdc_physics.h"
#include "mmdc_motion.h"
#include "mmdc_skin.h"

#define ANIM_SETTLE_STEPS 36
#define ANIM_STATIC_RELAX_STEPS 120   /* zero-gravity relaxation of the static preview (gap/collision settle) */
typedef struct Animator {
    const PmxModel *model;
    Rig rig;
    PhysicsWorld physics;
    Skinner skinner;
    MotionPlayer motion;
    char physicsInfo[512];
    Vec3 *restPositions;
    int *boneBody;
    float *manualWeights, *finalWeights;
    int morphCount;
    float time;
    int loop, physicsEnabled;
    int rootBone;                 /* "全ての親": its global rotation gives the model's back direction */
    float hairVisualClearance;    /* post-bake outward shift of the long back-hair bones (PMX units; 0.36 = 3 cm) */
} Animator;

void anim_init(Animator *a, const PmxModel *m);
void anim_free(Animator *a);
int anim_add_vmd(Animator *a, const wchar_t *path, char *info, size_t infoCap, char *err, size_t errCap);
void anim_clear_motion(Animator *a);
int anim_has_motion(const Animator *a);
uint32_t anim_max_frame(const Animator *a);
float anim_duration(const Animator *a);
float anim_time(const Animator *a);
float anim_frame(const Animator *a);
int anim_at_end(const Animator *a);
void anim_set_manual_morphs(Animator *a, const float *weights, int count);
void anim_set_loop(Animator *a, int loop);
void anim_set_physics_enabled(Animator *a, int enabled);
void anim_reset(Animator *a);
void anim_seek(Animator *a, float seconds);
void anim_update(Animator *a, float dt);
#endif
