#include "mmdc_animator.h"
#include "mmdc_common.h"

static void apply_physics_to_bones(Animator *a) {
    const PmxModel *m = a->model; PhysicsWorld *w = &a->physics;
    /* Visible back-hair clearance: the 3 cm hair/garment constraint above works on physics
     * proxies (hair capsule vs garment box); on the rendered mesh the skinned hair could still
     * read as lying on the clothes. Add a small model-space outward shift to the two lower
     * back-hair bones (Hair12 / Hair13) so the strand visibly lifts off the back garment in
     * BOTH the static preview and dance playback. The crown bone Hair11 stays anchored at the
     * head; the fade (0 at crown, 0.65 at mid, 1.0 at tip) bends the strand off the back
     * smoothly instead of detaching it. "Behind the back" is -Z in the root bone's frame
     * (rest pose: Hair tips already point toward -Z; face is +Z). */
    float bias = a->hairVisualClearance;
    Vec3 backDir = v3_zero();
    if (bias > 0.0f && a->rootBone >= 0 && a->rootBone < a->rig.n)
        backDir = q_rot(a->rig.globalRot[a->rootBone], v3(0, 0, -1));
    for (int oi = 0; oi < a->rig.orderCount; ++oi) {
        int bi = a->rig.order[oi]; if (bi < 0 || bi >= m->boneCount) continue; int bodyIdx = a->boneBody[bi]; if (bodyIdx < 0 || bodyIdx >= w->bodyCount) continue;
        /* particle bake already published the fitted bone-head position and rotation */
        const PhysicsBody *b = &w->bodies[bodyIdx];
        Vec3 gp = b->position;
        Quat gr = q_normalize(q_mul(b->orientation, q_conj(b->restOrientation)));
        if (bias > 0.0f) {
            const char *bn = m->bones[bi].name;
            if (bn && strstr(bn, "Hair12")) gp = v3_add(gp, v3_mul(backDir, bias * 0.65f));
            else if (bn && strstr(bn, "Hair13")) gp = v3_add(gp, v3_mul(backDir, bias));
        }
        rig_set_global_pose(&a->rig, bi, gp, gr);
    }
}
static void pose_and_physics(Animator *a, float dt) {
    rig_reset(&a->rig); motion_apply_bones(&a->motion, a->time * 30.0f, &a->rig); rig_solve_fk(&a->rig); rig_solve_ik(&a->rig);
    if (a->physicsEnabled) {
        physics_sync_kinematics(&a->physics, a->rig.globalRot, a->rig.globalPos, a->restPositions, a->rig.n);
        if (dt > 0) physics_step(&a->physics, dt);
        apply_physics_to_bones(a); rig_solve_fk(&a->rig);
    }
}
static void eval(Animator *a, float dt) {
    pose_and_physics(a, dt);
    if (a->morphCount > 0) motion_sample_morphs(&a->motion, a->time * 30.0f, a->finalWeights, a->morphCount);
    for (int i = 0; i < a->morphCount; ++i) if (a->manualWeights[i] > a->finalWeights[i]) a->finalWeights[i] = a->manualWeights[i];
    skinner_update(&a->skinner, a->finalWeights, a->morphCount, &a->rig);
}

void anim_init(Animator *a, const PmxModel *m) {
    memset(a, 0, sizeof *a); const char *s; a->model = m; a->loop = 1; a->physicsEnabled = 1; a->morphCount = m->morphCount;
    rig_init(&a->rig, m); physics_init(&a->physics, m, a->physicsInfo, sizeof a->physicsInfo); skinner_init(&a->skinner, m); motion_init(&a->motion, m);
    a->rootBone = rig_find_bone(&a->rig, "全ての親"); if (a->rootBone < 0) a->rootBone = 0;
    a->hairVisualClearance = 0.36f; /* 3 cm; MMDCPP_HAIRBIAS overrides in PMX units, 0 disables */
    if ((s = getenv("MMDCPP_HAIRBIAS"))) { float v = (float)atof(s); if (v >= 0.0f && v <= 1.5f) a->hairVisualClearance = v; }
    a->restPositions = (Vec3 *)mc_xcalloc((size_t)(m->boneCount ? m->boneCount : 1) * sizeof(Vec3)); for (int i = 0; i < m->boneCount; ++i) a->restPositions[i] = m->bones[i].position;
    if ((s = getenv("MMDCPP_GRAVITY"))) { float g = (float)atof(s); if (g >= -300 && g <= 0) a->physics.gravityY = g; }
    int iter = 12; if ((s = getenv("MMDCPP_PHY_ITER"))) { int v = atoi(s); if (v >= 1 && v <= 32) iter = v; } a->physics.iterations = iter;
    float spring = 0; if ((s = getenv("MMDCPP_SPRING"))) { float v = (float)atof(s); if (v >= 0 && v <= 0.5f) spring = v; } a->physics.springLinear = spring; a->physics.springAngular = spring * 0.67f;
    float soft = 0.24f; if ((s = getenv("MMDCPP_COLLIDE"))) { float v = (float)atof(s); if (v >= 0.05f && v <= 1) soft = v; } physics_set_collision_softness(&a->physics, soft);
    int m2 = 15; float minD = 0.10f, angS = 0.6f; if ((s = getenv("MMDCPP_M2COL"))) { int v = atoi(s); if (v >= 0 && v <= 15) m2 = v; } if ((s = getenv("MMDCPP_M2MIN"))) { float v = (float)atof(s); if (v >= 0 && v <= 0.8f) minD = v; } if ((s = getenv("MMDCPP_M2ANG"))) { float v = (float)atof(s); if (v >= 0.05f && v <= 3) angS = v; } physics_set_mode2_collision(&a->physics, m2, minD, angS);
    float hpad = 1.0f, hang = 2.0f; if ((s = getenv("MMDCPP_HAIRPAD"))) { float v = (float)atof(s); if (v >= 0.15f && v <= 3.5f) hpad = v; } if ((s = getenv("MMDCPP_HAIRANG"))) { float v = (float)atof(s); if (v >= 0.05f && v <= 3) hang = v; } physics_set_hair_collision(&a->physics, hpad, hang);
    float boxRot = 0.25f; if ((s = getenv("MMDCPP_BOXANGMAX"))) { float v = (float)atof(s); if (v >= 0 && v <= 1.5f) boxRot = v; } a->physics.mode2BoxMaxRotPerStep = boxRot;
    a->boneBody = (int *)mc_xmalloc((size_t)(m->boneCount ? m->boneCount : 1) * sizeof(int)); for (int i = 0; i < m->boneCount; ++i) a->boneBody[i] = -1;
    for (int i = 0; i < a->physics.bodyCount; ++i) { const PhysicsBody *b = &a->physics.bodies[i]; if (pb_kinematic(b) || b->boneIndex < 0 || b->boneIndex >= m->boneCount) continue; a->boneBody[b->boneIndex] = i; }
    a->manualWeights = (float *)mc_xcalloc((size_t)(m->morphCount ? m->morphCount : 1) * sizeof(float)); a->finalWeights = (float *)mc_xcalloc((size_t)(m->morphCount ? m->morphCount : 1) * sizeof(float));
    anim_reset(a);
}
void anim_free(Animator *a) { free(a->restPositions); free(a->boneBody); free(a->manualWeights); free(a->finalWeights); motion_free(&a->motion); skinner_free(&a->skinner); physics_free(&a->physics); rig_free(&a->rig); memset(a, 0, sizeof *a); }
int anim_add_vmd(Animator *a, const wchar_t *path, char *info, size_t infoCap, char *err, size_t errCap) { return motion_load(&a->motion, path, info, infoCap, err, errCap); }
int anim_has_motion(const Animator *a) { return a->motion.loadedAny; }
void anim_clear_motion(Animator *a) { motion_clear(&a->motion); anim_reset(a); }
uint32_t anim_max_frame(const Animator *a) { return a->motion.maxFrame; }
float anim_duration(const Animator *a) { return motion_duration(&a->motion); }
float anim_time(const Animator *a) { return a->time; }
float anim_frame(const Animator *a) { return a->time * 30.0f; }
int anim_at_end(const Animator *a) { if (!anim_has_motion(a) || a->loop) return 0; float d = anim_duration(a); return a->time >= (d > 1e-4f ? d - 1e-4f : 0); }
void anim_set_manual_morphs(Animator *a, const float *weights, int count) {
    for (int i = 0; i < a->morphCount; ++i) a->manualWeights[i] = 0; int n = count < a->morphCount ? count : a->morphCount; for (int i = 0; i < n; ++i) a->manualWeights[i] = mc_clampf(weights[i], 0, 1);
}
void anim_set_loop(Animator *a, int loop) { a->loop = loop ? 1 : 0; }
void anim_set_physics_enabled(Animator *a, int enabled) {
    if (enabled && !a->physicsEnabled) physics_reset(&a->physics); a->physicsEnabled = enabled ? 1 : 0;
}
/* Static preview (no VMD loaded): relax the physics at zero gravity so the authored T-pose
 * cloth drape is preserved, but the back hair still gets pushed out of the garment boxes by
 * the same hair_cloth_clearance() the dance playback uses. Without this the static view never
 * ran physics_step() at all, so the hair/garment gap was invisible until a motion was loaded. */
static void static_relax(Animator *a) {
    if (!a->physicsEnabled) return;
    float savedGravity = a->physics.gravityY;
    a->physics.gravityY = 0.0f;
    for (int i = 0; i < ANIM_STATIC_RELAX_STEPS; ++i) pose_and_physics(a, 1.0f / 60.0f);
    a->physics.gravityY = savedGravity;
}
void anim_reset(Animator *a) {
    a->time = 0; physics_reset(&a->physics);
    if (a->physicsEnabled) {
        if (anim_has_motion(a)) for (int i = 0; i < ANIM_SETTLE_STEPS; ++i) pose_and_physics(a, 1.0f / 60.0f);
        else static_relax(a);
    }
    eval(a, 0.0f);
}
void anim_seek(Animator *a, float seconds) {
    float dur = anim_duration(a); if (!anim_has_motion(a) || dur <= 0) { anim_reset(a); return; }
    float target = mc_clampf(seconds, 0, dur); physics_reset(&a->physics);
    if (a->physicsEnabled) {
        float step = 1.0f / 60.0f; for (int i = 0; i < ANIM_SETTLE_STEPS; ++i) pose_and_physics(a, step);
        int steps = (int)floorf(target / step + 1e-5f); for (int i = 1; i <= steps; ++i) { a->time = (float)i * step; pose_and_physics(a, step); }
    }
    a->time = target; eval(a, 0.0f);
}
void anim_update(Animator *a, float dt) {
    if (!anim_has_motion(a)) {
        a->time = 0;
        if (a->physicsEnabled && a->physics.steps == 0) static_relax(a); /* re-enable B / clear VMD U */
        eval(a, 0.0f); return;
    }
    float dur = anim_duration(a); int wrapped = 0;
    if (dt > 0 && dur > 0) {
        float nt = a->time + dt;
        if (nt >= dur) { if (a->loop) { nt = fmodf(nt, dur); wrapped = 1; } else nt = dur; }
        a->time = nt;
    }
    if (wrapped) { physics_reset(&a->physics); if (a->physicsEnabled) for (int i = 0; i < ANIM_SETTLE_STEPS; ++i) pose_and_physics(a, 1.0f / 60.0f); }
    eval(a, dt > 0 ? dt : 0.0f);
}
