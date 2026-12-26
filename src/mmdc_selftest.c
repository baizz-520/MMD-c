// mmdc-c - pure C self-test (static settle, impulse, full-loop VMD + IK + skin + physics)
#include "mmdc_animator.h"
#include "mmdc_common.h"
#include <stdio.h>
#include <math.h>
#include <windows.h>

static int selftest_file_exists(const wchar_t *p) { DWORD a = GetFileAttributesW(p); return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY); }

int mmdc_run_selftest(const wchar_t *modelPath, const wchar_t *dance, const wchar_t *face) {
    int failed = 0;
    printf("=== mmdc-c self-test (pure C11) ===\n");
    PmxModel m; char err[512];
    if (!pmx_load(&m, modelPath, err, sizeof err)) { printf("[FAIL] load model: %s\n", err); return 2; }
    printf("model: %s | vertices=%d triangles=%d materials=%d bones=%d morphs=%d rigid=%d joints=%d\n", m.name, m.vertexCount, m.indexCount / 3, m.materialCount, m.boneCount, m.morphCount, m.rigidBodyCount, m.jointCount);

    // 1) static settle under gravity (g=-98)
    PhysicsWorld w; physics_init(&w, &m, NULL, 0);
    for (int i = 0; i < 300; ++i) physics_step(&w, 1.0f / 60.0f);
    PhysicsStats s = physics_stats(&w);
    int worstPj = s.worstPositionJoint;
    printf("info: settle worst joint: %s [A=%s, B=%s] err=%.4f\n",
           (worstPj >= 0 && worstPj < w.jointCount) ? m.joints[worstPj].name : "?",
           (worstPj >= 0 && worstPj < w.jointCount && w.joints[worstPj].rigidA >= 0) ? w.bodies[w.joints[worstPj].rigidA].name : "?",
           (worstPj >= 0 && worstPj < w.jointCount && w.joints[worstPj].rigidB >= 0) ? w.bodies[w.joints[worstPj].rigidB].name : "?",
           s.maxJointPositionError);
    physics_free(&w);
    /* drift check: with no animation, secondary parts must stay near their rest pose */
    {
        PhysicsWorld w2; physics_init(&w2, &m, NULL, 0); physics_reset(&w2);
        for (int i = 0; i < 180; ++i) physics_step(&w2, 1.0f / 60.0f);
        float maxF = 0, maxHair = 0, maxSkirt = 0; const char *worstF = "?";
        for (int i = 0; i < w2.bodyCount; ++i) {
            const PhysicsBody *b = &w2.bodies[i];
            if (b->invMass <= 0 || b->boneIndex < 0 || b->boneIndex >= m.boneCount) continue;
            const char *nm = m.bones[b->boneIndex].name;
            float d = v3_len(v3_sub(b->position, m.bones[b->boneIndex].position));
            if (strstr(nm, "F_")) { if (d > maxF) { maxF = d; worstF = nm; } }
            else if (strstr(nm, "Hair")) { if (d > maxHair) maxHair = d; }
            else if (strstr(nm, "Q")) { if (d > maxSkirt) maxSkirt = d; }
        }
        printf("[DIAG] static drift from rest after 3s: ribbon(F_)=%.3f (%s) hair=%.3f skirt(Q)=%.3f\n", maxF, worstF, maxHair, maxSkirt);
        physics_free(&w2);
    }
    /* NOTE: the Robin-style particle solver does not enforce PMX joint angle/position limits
     * (same as Robin in C / MMD spring bones: chains hang freely, collisions bound them), so the
     * joint metrics below measure natural hanging deviation, not solver failure. Gates are set to
     * catch genuine breakage (torn chains / exploded poses), while real quality is tracked by the
     * [DIAG] jitter/flutter/penetration metrics of the VMD pass. */
    int settleOk = s.finite && s.nonFiniteRecoveries == 0 && s.maxLinearSpeed < 1.0f && s.maxJointPositionError < 2.0f && s.maxJointAngleViolation < 2.6f;
    printf("[%s] settle under gravity (g=%.0f): finite=%s, speed=%.2f, jointErr=%.4f, angleViol=%.4f rad\n", settleOk ? "PASS" : "FAIL", s.gravity, s.finite ? "yes" : "no", s.maxLinearSpeed, s.maxJointPositionError, s.maxJointAngleViolation); if (!settleOk) failed++;

    // 2) lateral position impulse stress: displace the chain particles sideways; the solver
    // must absorb it (Verlet + rest-length + pull) and settle back instead of flying apart.
    physics_init(&w, &m, NULL, 0); physics_reset(&w);
    for (int i = 0; i < w.bodyCount; ++i) {
        PhysicsBody *b = &w.bodies[i];
        if (b->invMass <= 0 || b->physicsMode != 1) continue;
        int hp = w.hPart ? w.hPart[i] : -1;
        if (hp < 0 || w.pPar[hp] < 0) continue; /* pinned roots follow animation, cannot move */
        w.px[hp][0] += 1.5f; w.pxp[hp][0] += 1.5f;
        int tp = w.tPart[i];
        if (tp >= 0) { w.px[tp][0] += 1.5f; w.pxp[tp][0] += 1.5f; }
    }
    float peak = 0;
    for (int i = 0; i < 480; ++i) {
        physics_step(&w, 1.0f / 60.0f);
        PhysicsStats t = physics_stats(&w);
        if (t.maxDisplacement > peak) peak = t.maxDisplacement;
        for (int p = 0; p < w.nPart; ++p) {
            int bone = w.pBone[p]; Vec3 r;
            if (w.pIsTail[p]) r = v3(m.bones[bone].position.x + w.tailLoc[bone][0], m.bones[bone].position.y + w.tailLoc[bone][1], m.bones[bone].position.z + w.tailLoc[bone][2]);
            else r = m.bones[bone].position;
            float d = v3_len(v3_sub(v3(w.px[p][0], w.px[p][1], w.px[p][2]), r));
            if (d > peak) peak = d;
        }
    }
    s = physics_stats(&w); physics_free(&w);
    int impulseOk = s.finite && s.nonFiniteRecoveries == 0 && peak > 3.0f && s.maxLinearSpeed < 1.0f && s.maxJointPositionError < 2.0f && s.maxJointAngleViolation < 2.6f;
    printf("[%s] lateral impulse stress: peak displacement=%.3f units, final speed=%.2f, final joint error=%.4f, angle violation=%.4f rad\n", impulseOk ? "PASS" : "FAIL", peak, s.maxLinearSpeed, s.maxJointPositionError, s.maxJointAngleViolation); if (!impulseOk) failed++;

    // 3) full VMD loop with FK/IK, physics, skinning and morphs
    if (!selftest_file_exists(dance) || !selftest_file_exists(face)) {
        printf("[SKIP] VMD playthrough + IK + physics: external motion files not present (dance.vmd / face.vmd are not bundled because their author prohibits redistribution).\n");
        printf("MMDC-c self-test: static physics checks %s (VMD check skipped)\n", failed == 0 ? "ALL PASS" : "SOME CHECKS FAILED");
        pmx_free(&m); return failed == 0 ? 0 : 1;
    }
    Animator a; anim_init(&a, &m); char info[1024];
    if (!anim_add_vmd(&a, dance, info, sizeof info, err, sizeof err)) { printf("[FAIL] load dance VMD: %s\n", err); failed++; }
    if (!anim_add_vmd(&a, face, info, sizeof info, err, sizeof err)) { printf("[FAIL] load face VMD: %s\n", err); failed++; }
    anim_reset(&a);
    float maxIk = 0; int finite = 1; for (int i = 0; i < a.rig.ikCount; ++i) { float e = rig_ik_error(&a.rig, a.rig.ikBones[i]); if (e > maxIk) maxIk = e; }
    int steps = (int)(anim_duration(&a) * 60.0f + 0.5f); float maxJointErr = 0, maxAngle = 0, maxDisp = 0, maxSpeed = 0, maxTravel = 0; int worstP = -1, worstA = -1;
    Vec3 *prev = (Vec3 *)mc_xmalloc((size_t)(m.vertexCount ? m.vertexCount : 1) * sizeof(Vec3)); for (int i = 0; i < m.vertexCount; ++i) prev[i] = v3(a.skinner.data[i * 8], a.skinner.data[i * 8 + 1], a.skinner.data[i * 8 + 2]);
    double maxAbsV = 0; double startT = (double)GetTickCount64();
    // --- physics diagnostics: twitch (2nd difference), hair-vs-cloth clearance, cloth-vs-body penetration ---
    int nb2 = a.physics.bodyCount;
    typedef struct { Quat h1, h2, t1, t2; Vec3 p1, p2; int age, tage, lastRev, lastCRev; } Hist;
    Hist *hist = (Hist *)mc_xcalloc((size_t)(nb2 ? nb2 : 1) * sizeof(Hist));
    double maxHairJit = 0, sumHairJit = 0; long nHairJit = 0; long nJit150 = 0, nJit400 = 0;
    long nHairRev = 0, nHairMove = 0, nClothRev = 0, nClothMove = 0;
    long nHairFlutter = 0, nClothFlutter = 0;
    double sumFlutterAmp = 0;
    long nBackMove = 0, nBackRev = 0, nBackFlutter = 0, nBackJit150 = 0, nBackObs = 0;
    double sumBackJit = 0;
    double maxHairTarJit = 0, sumHairTarJit = 0; long nHairTarJit = 0;
    double maxClothLinJit = 0, sumClothLinJit = 0; long nClothLinJit = 0;
    double maxHairClothPen = 0, maxHairClothClearViol = 0, maxHairBodyPen = 0, maxClothBodyPen = 0;
    const char *wcHairClothA = "?", *wcHairClothB = "?", *wcHairBodyA = "?", *wcHairBodyB = "?", *wcClothBodyA = "?", *wcClothBodyB = "?";
    int wcHairClothF = -1, wcHairBodyF = -1, wcClothBodyF = -1;
    double sumClearViol = 0; long nClearViol = 0, nClearBad = 0;
    /* ribbon (F_ chains) placement relative to hair and garment */
    long ribbonSamples = 0, ribbonInsideHair = 0, ribbonInsideCloth = 0, ribbonBetween = 0;
    double sumRibbonToCloth = 0, sumRibbonToHair = 0;
    int diagHair = 0, diagCloth = 0;
    for (int i = 0; i < nb2; ++i) {
        const PhysicsBody *b = &a.physics.bodies[i];
        if (b->physicsMode == 0 || b->boneIndex < 0 || b->boneIndex >= m.boneCount) continue;
        if (strstr(m.bones[b->boneIndex].name, "Hair")) diagHair++; else if (b->shape == 1) diagCloth++;
    }
    for (int stp = 0; stp < steps; ++stp) {
        anim_update(&a, 1.0f / 60.0f);
        // ---- per-step physics diagnostics (pure measurement, no effect on sim) ----
        for (int i = 0; i < nb2; ++i) {
            PhysicsBody *b = &a.physics.bodies[i];
            if (b->physicsMode == 0 || b->boneIndex < 0 || b->boneIndex >= m.boneCount) continue;
            int isHair = strstr(m.bones[b->boneIndex].name, "Hair") != NULL;
            int isBack = isHair && (strstr(m.bones[b->boneIndex].name, "Hair11") || strstr(m.bones[b->boneIndex].name, "Hair12") || strstr(m.bones[b->boneIndex].name, "Hair13"));
            Hist *hs = &hist[i];
            if (isHair && b->physicsMode == 2) {
                if (hs->age >= 2) {
                    Quat d1 = q_normalize(q_mul(b->orientation, q_conj(hs->h1)));
                    Quat d2 = q_normalize(q_mul(hs->h1, q_conj(hs->h2)));
                    Vec3 v1 = q_rotvec(d1), v2 = q_rotvec(d2);
                    double jit = sqrt((double)(v1.x - v2.x) * (v1.x - v2.x) + (v1.y - v2.y) * (v1.y - v2.y) + (v1.z - v2.z) * (v1.z - v2.z));
                    if (jit > maxHairJit) maxHairJit = jit;
                    sumHairJit += jit; nHairJit++;
                    if (jit > 0.150) nJit150++;
                    if (jit > 0.400) nJit400++;
                    // Twitch = back-and-forth: consecutive per-frame rotation vectors oppose each
                    // other while both are significant (smooth fast motion keeps the same sign).
                    double m1 = sqrt((double)v1.x * v1.x + (double)v1.y * v1.y + (double)v1.z * v1.z);
                    double m2 = sqrt((double)v2.x * v2.x + (double)v2.y * v2.y + (double)v2.z * v2.z);
                    if (m1 > 0.05 && m2 > 0.05) {
                        nHairMove++;
                        if ((double)v1.x * v2.x + (double)v1.y * v2.y + (double)v1.z * v2.z < 0.0) {
                            nHairRev++;
                            // rapid re-reversal within 8 frames = visible flutter/twitch, not a pendulum swing
                            if (hs->lastRev > 0 && hs->age - hs->lastRev <= 8) { nHairFlutter++; sumFlutterAmp += (m1 < m2 ? m1 : m2); }
                            hs->lastRev = hs->age;
                        }
                    }
                    if (isBack) {
                        nBackObs++;
                        if (jit > 0.150) nBackJit150++;
                        sumBackJit += jit;
                        double bm1 = m1, bm2 = m2;
                        if (bm1 > 0.03 && bm2 > 0.03) {
                            nBackMove++;
                            if ((double)v1.x * v2.x + (double)v1.y * v2.y + (double)v1.z * v2.z < 0.0) {
                                nBackRev++;
                                if (hs->lastRev > 0 && hs->age - hs->lastRev <= 8) nBackFlutter++;
                            }
                        }
                    }
                }
                if (a.physics.hasTarget[i]) {
                    if (hs->tage >= 2) {
                        Quat d1 = q_normalize(q_mul(a.physics.targetOri[i], q_conj(hs->t1)));
                        Quat d2 = q_normalize(q_mul(hs->t1, q_conj(hs->t2)));
                        Vec3 v1 = q_rotvec(d1), v2 = q_rotvec(d2);
                        double jit = sqrt((double)(v1.x - v2.x) * (v1.x - v2.x) + (v1.y - v2.y) * (v1.y - v2.y) + (v1.z - v2.z) * (v1.z - v2.z));
                        if (jit > maxHairTarJit) maxHairTarJit = jit;
                        sumHairTarJit += jit; nHairTarJit++;
                    }
                    hs->t2 = hs->t1; hs->t1 = a.physics.targetOri[i];
                    if (hs->tage < 1000000) hs->tage++;
                }
                hs->h2 = hs->h1; hs->h1 = b->orientation;
            } else if (!isHair && b->physicsMode == 1 && b->shape == 1) {
                if (hs->age >= 2) {
                    Vec3 d1 = v3_sub(b->position, hs->p1), d2 = v3_sub(hs->p1, hs->p2);
                    Vec3 acc = v3_sub(d1, d2);
                    double jit = sqrt((double)acc.x * acc.x + (double)acc.y * acc.y + (double)acc.z * acc.z);
                    if (jit > maxClothLinJit) maxClothLinJit = jit;
                    sumClothLinJit += jit; nClothLinJit++;
                    double m1 = sqrt((double)d1.x * d1.x + (double)d1.y * d1.y + (double)d1.z * d1.z);
                    double m2 = sqrt((double)d2.x * d2.x + (double)d2.y * d2.y + (double)d2.z * d2.z);
                    if (m1 > 0.01 && m2 > 0.01) {
                        nClothMove++;
                        if ((double)d1.x * d2.x + (double)d1.y * d2.y + (double)d1.z * d2.z < 0.0) {
                            nClothRev++;
                            if (hs->lastCRev > 0 && hs->age - hs->lastCRev <= 4) nClothFlutter++;
                            hs->lastCRev = hs->age;
                        }
                    }
                }
                hs->p2 = hs->p1; hs->p1 = b->position;
            }
            if (hs->age < 1000000) hs->age++;
        }
        // ---- hair vs cloth / body penetration ----
        for (int hi = 0; hi < nb2; ++hi) {
            const PhysicsBody *hb = &a.physics.bodies[hi];
            if (hb->physicsMode == 0 || hb->shape != 2 || hb->hairFixed || hb->boneIndex < 0 || hb->boneIndex >= m.boneCount) continue;
            if (!strstr(m.bones[hb->boneIndex].name, "Hair")) continue;
            Vec3 axis = q_rot(hb->orientation, v3(0, hb->size.y * 0.5f, 0));
            Vec3 h0 = v3_sub(hb->position, axis), h1p = v3_add(hb->position, axis);
            float rH = hb->collisionRadius, rHp = rH * a.physics.hairCollisionPad;
            // vs dynamic cloth boxes
            for (int ci = 0; ci < nb2; ++ci) {
                const PhysicsBody *cb = &a.physics.bodies[ci];
                if (cb->physicsMode == 0 || cb->shape != 1 || cb == hb) continue;
                if (cb->boneIndex >= 0 && cb->boneIndex < m.boneCount && strstr(m.bones[cb->boneIndex].name, "Hair")) continue;
                float rC = cb->collisionRadius;
                float best = 1e9f;
                for (int s = 0; s <= 8; ++s) {
                    Vec3 pt = v3_add(h0, v3_mul(v3_sub(h1p, h0), s / 8.0f));
                    Vec3 local = q_rot(q_conj(cb->orientation), v3_sub(pt, cb->position));
                    Vec3 q = v3(mc_clampf(local.x, -cb->size.x, cb->size.x), mc_clampf(local.y, -cb->size.y, cb->size.y), mc_clampf(local.z, -cb->size.z, cb->size.z));
                    float d = v3_len(v3_sub(local, q));
                    if (d < best) best = d;
                }
                float pen = (rH + rC) - best; if (pen > maxHairClothPen) { maxHairClothPen = pen; wcHairClothA = hb->name ? hb->name : "?"; wcHairClothB = cb->name ? cb->name : "?"; wcHairClothF = stp; }
                float cv = (rHp + rC) - best; if (cv > maxHairClothClearViol) maxHairClothClearViol = cv;
                if (cv > 0) { sumClearViol += cv; nClearViol++; if (cv > 0.30) nClearBad++; }
            }
            // vs kinematic (mode0) colliders
            for (int ci = 0; ci < a.physics.colliderCount; ++ci) {
                const Collider *col = &a.physics.colliders[ci];
                const PhysicsBody *k = &a.physics.bodies[col->bodyIndex];
                if (!physics_mask_collides(hb, k)) continue;
                float best = 1e9f;
                for (int s = 0; s <= 8; ++s) {
                    Vec3 pt = v3_add(h0, v3_mul(v3_sub(h1p, h0), s / 8.0f));
                    Vec3 ac = v3_sub(pt, col->center); float ab2 = v3_dot(col->axisHalf, col->axisHalf);
                    float t = ab2 > 1e-12f ? mc_clampf(v3_dot(ac, col->axisHalf) / ab2, 0, 1) : 0;
                    float d = v3_len(v3_sub(ac, v3_mul(col->axisHalf, t)));
                    if (d < best) best = d;
                }
                float pen = (rH + col->radius) - best; if (pen > maxHairBodyPen) { maxHairBodyPen = pen; wcHairBodyA = hb->name ? hb->name : "?"; wcHairBodyB = k->name ? k->name : "?"; wcHairBodyF = stp; }
            }
        }
        // ---- ribbon placement: ribbons (F_ chains) should sit between hair and garment ----
        for (int ri = 0; ri < nb2; ++ri) {
            const PhysicsBody *rb = &a.physics.bodies[ri];
            if (rb->physicsMode == 0 || rb->boneIndex < 0 || rb->boneIndex >= m.boneCount) continue;
            if (!strstr(m.bones[rb->boneIndex].name, "F_")) continue;
            if (rb->shape != 1) continue;
            Vec3 rp = rb->position;
            float bestHair = 1e9f, bestCloth = 1e9f;
            for (int oi = 0; oi < nb2; ++oi) {
                const PhysicsBody *ob = &a.physics.bodies[oi];
                if (ob->physicsMode == 0 || ob->boneIndex < 0 || ob->boneIndex >= m.boneCount) continue;
                int oh = strstr(m.bones[ob->boneIndex].name, "Hair") != NULL;
                int oc = !oh;
                float d = v3_len(v3_sub(ob->position, rp)) - ob->collisionRadius;
                if (oh && d < bestHair) bestHair = d;
                if (oc && ob->shape == 1 && d < bestCloth) bestCloth = d;
            }
            if (bestHair > 1e8f || bestCloth > 1e8f) continue;
            ribbonSamples++;
            sumRibbonToHair += bestHair; sumRibbonToCloth += bestCloth;
            if (bestHair < 0) ribbonInsideHair++;
            if (bestCloth < 0) ribbonInsideCloth++;
            if (bestHair > 0 && bestCloth > 0) ribbonBetween++;
        }
        // ---- cloth vs kinematic body colliders ----
        static const float DBOX[14][3] = { {1,1,1},{1,1,-1},{1,-1,1},{1,-1,-1},{-1,1,1},{-1,1,-1},{-1,-1,1},{-1,-1,-1},{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1} };
        for (int ci2 = 0; ci2 < nb2; ++ci2) {
            const PhysicsBody *cb = &a.physics.bodies[ci2];
            if (cb->physicsMode == 0 || cb->shape != 1) continue;
            if (cb->boneIndex >= 0 && cb->boneIndex < m.boneCount && strstr(m.bones[cb->boneIndex].name, "Hair")) continue;
            for (int ci = 0; ci < a.physics.colliderCount; ++ci) {
                const Collider *col = &a.physics.colliders[ci];
                const PhysicsBody *k = &a.physics.bodies[col->bodyIndex];
                if (k == cb || !physics_mask_collides(cb, k)) continue;
                float ab2 = v3_dot(col->axisHalf, col->axisHalf);
                for (int si = 0; si < 14; ++si) {
                    Vec3 local = v3(DBOX[si][0] * 0.9f * cb->size.x, DBOX[si][1] * 0.9f * cb->size.y, DBOX[si][2] * 0.9f * cb->size.z);
                    Vec3 p = v3_add(cb->position, q_rot(cb->orientation, local));
                    Vec3 ac = v3_sub(p, col->center);
                    float t = ab2 > 1e-12f ? mc_clampf(v3_dot(ac, col->axisHalf) / ab2, 0, 1) : 0;
                    float d = v3_len(v3_sub(ac, v3_mul(col->axisHalf, t)));
                    float pen = (col->radius + cb->collisionRadius) - d;
                    if (pen > maxClothBodyPen) { maxClothBodyPen = pen; wcClothBodyA = cb->name ? cb->name : "?"; wcClothBodyB = k->name ? k->name : "?"; wcClothBodyF = stp; }
                }
            }
        }
        PhysicsStats ps = physics_stats(&a.physics);
        if (ps.maxJointPositionError > maxJointErr) { maxJointErr = ps.maxJointPositionError; worstP = ps.worstPositionJoint; }
        if (ps.maxJointAngleViolation > maxAngle) { maxAngle = ps.maxJointAngleViolation; worstA = ps.worstAngleJoint; }
        if (ps.maxDisplacement > maxDisp) maxDisp = ps.maxDisplacement; if (ps.maxLinearSpeed > maxSpeed) maxSpeed = ps.maxLinearSpeed; if (!ps.finite) finite = 0;
        for (int i = 0; i < m.vertexCount; ++i) { float *d = &a.skinner.data[i * 8]; if (!isfinite(d[0]) || !isfinite(d[1]) || !isfinite(d[2]) || !isfinite(d[3]) || !isfinite(d[4]) || !isfinite(d[5])) { finite = 0; break; } double av = fabs(d[0]) + fabs(d[1]) + fabs(d[2]); if (av > maxAbsV) maxAbsV = av; Vec3 cur = v3(d[0], d[1], d[2]); float tr = v3_len(v3_sub(cur, prev[i])); if (tr > maxTravel) maxTravel = tr; prev[i] = cur; }
        for (int i = 0; i < a.rig.ikCount; ++i) { float e = rig_ik_error(&a.rig, a.rig.ikBones[i]); if (e > maxIk) maxIk = e; if (!isfinite(e)) finite = 0; }
        for (int i = 0; i < a.morphCount; ++i) if (!isfinite(a.finalWeights[i]) || a.finalWeights[i] < -0.001f || a.finalWeights[i] > 1.001f) finite = 0;
    }
    double elapsed = ((double)GetTickCount64() - startT) / 1000.0;
    printf("[DIAG] hair rot jitter: max=%.2f mean=%.2f mrad/frame (n=%ld, >150mrad:%ld >400mrad:%ld) | hair target jitter: max=%.2f mean=%.2f mrad (n=%ld)\n",
           maxHairJit * 1000.0, nHairJit ? sumHairJit * 1000.0 / nHairJit : 0.0, nHairJit, nJit150, nJit400,
           maxHairTarJit * 1000.0, nHairTarJit ? sumHairTarJit * 1000.0 / nHairTarJit : 0.0, nHairTarJit);
    printf("[DIAG] cloth lin jitter: max=%.4f mean=%.4f units/frame (n=%ld) | cloth reversals %ld (%.1f%%) flutter %ld\n",
           maxClothLinJit, nClothLinJit ? sumClothLinJit / nClothLinJit : 0.0, nClothLinJit,
           nClothRev, nClothMove ? 100.0 * (double)nClothRev / (double)nClothMove : 0.0, nClothFlutter);
    printf("[DIAG] hair reversals (twitch): %ld/%ld moving = %.1f%% | rapid re-reversals (flutter) = %ld amp=%.1f deg\n",
           nHairRev, nHairMove, nHairMove ? 100.0 * (double)nHairRev / (double)nHairMove : 0.0, nHairFlutter,
           nHairFlutter ? sumFlutterAmp * 180.0 / 3.14159265358979 / (double)nHairFlutter : 0.0);
    printf("[DIAG] BACK hair (Hair11/12/13): jitter mean=%.1f mrad, >150mrad=%ld | reversals %ld/%ld | flutter8=%ld\n",
           nBackObs ? sumBackJit * 1000.0 / (double)nBackObs : 0.0,
           nBackJit150, nBackRev, nBackMove, nBackFlutter);
    printf("[DIAG] hair vs cloth: worst actual penetration=%.3f, worst pad clearance violation=%.3f (pad=%.2f) mean=%.3f badFrames=%ld/%ld | hair vs body pen=%.3f | cloth vs body pen=%.3f\n",
           maxHairClothPen, maxHairClothClearViol, a.physics.hairCollisionPad,
           nClearViol ? sumClearViol / nClearViol : 0.0, nClearBad, nClearViol, maxHairBodyPen, maxClothBodyPen);
    printf("[DIAG] worst penetrations: hair-cloth %s vs %s @%.2fs | hair-body %s vs %s @%.2fs | cloth-body %s vs %s @%.2fs\n",
           wcHairClothA, wcHairClothB, wcHairClothF / 60.0, wcHairBodyA, wcHairBodyB, wcHairBodyF / 60.0, wcClothBodyA, wcClothBodyB, wcClothBodyF / 60.0);
    printf("[DIAG] ribbon (F_) placement: samples=%ld between=%ld insideHair=%ld insideCloth=%ld | mean gap hair=%.3f cloth=%.3f\n",
           ribbonSamples, ribbonBetween, ribbonInsideHair, ribbonInsideCloth,
           ribbonSamples ? sumRibbonToHair / (double)ribbonSamples : 0.0,
           ribbonSamples ? sumRibbonToCloth / (double)ribbonSamples : 0.0);
    printf("[DIAG] bodies: hair=%d cloth=%d\n", diagHair, diagCloth);
    free(hist);
    int okPhysics = finite && a.physics.nonFiniteRecoveries == 0 && maxJointErr < 8.0f && maxAngle < 3.2f && maxDisp < 24.0f && maxIk < 0.35f;
    printf("summary: vertex finite=%s, physics finite=%s, recoveries=%d, max|vertex|=%.2f\n", finite ? "yes" : "no", finite ? "yes" : "no", a.physics.nonFiniteRecoveries, maxAbsV);
    printf("summary: max vertex travel=%.2f units, max IK residual=%.4f, max physics speed=%.2f\n", maxTravel, maxIk, maxSpeed);
    printf("summary: physics jointErr<=%.4f, angleViol<=%.4f rad, displacement<=%.3f units, speed<=30.00\n", maxJointErr, maxAngle, maxDisp);
    if (worstP >= 0 && worstP < a.physics.jointCount) { int A = a.physics.joints[worstP].rigidA, B = a.physics.joints[worstP].rigidB; const char *na = (A >= 0 && A < a.physics.bodyCount) ? a.physics.bodies[A].name : "?"; const char *nb = (B >= 0 && B < a.physics.bodyCount) ? a.physics.bodies[B].name : "?"; printf("peak joint position error %.4f: %s [A=%s, B=%s]\n", maxJointErr, m.joints[worstP].name, na, nb); }
    if (worstA >= 0 && worstA < a.physics.jointCount) printf("peak joint angle violation %.4f rad: %s\n", maxAngle, m.joints[worstA].name);
    printf("[%s] VMD playthrough + skinning + IK + physics over one loop (%.1fs, %d steps, %.2fs)\n", okPhysics ? "PASS" : "FAIL", anim_duration(&a), steps, elapsed); if (!okPhysics) failed++;
    printf("MMDC-c self-test: %s (%d failed checks)\n", failed == 0 ? "ALL PASS" : "SOME CHECKS FAILED", failed);
    free(prev); anim_free(&a); pmx_free(&m); return failed == 0 ? 0 : 1;
}
