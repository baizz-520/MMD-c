// mmdc-c - pure C11 PBD secondary-motion physics
#ifndef MMDC_PHYSICS_H
#define MMDC_PHYSICS_H
#include "mmdc_pmx.h"

typedef struct PhysicsBody {
    const char *name;
    int boneIndex;
    uint8_t group, shape, physicsMode;
    uint16_t nonCollisionMask;
    Vec3 size;
    float mass, linearDamping, angularDamping, restitution, friction;
    Vec3 restPosition; Quat restOrientation;
    Vec3 position; Quat orientation;
    Vec3 linearVelocity, angularVelocity;
    float invMass, invInertia, collisionRadius, collisionBound;
    Vec3 boneToCenterLocal;
    float springK;
    uint8_t hairFixed;
    Quat smoothOri; uint8_t smoothInit;
} PhysicsBody;
static inline int pb_kinematic(const PhysicsBody *b) { return b->physicsMode == 0; }
static inline int pb_anchored(const PhysicsBody *b) { return b->physicsMode == 2; }

typedef struct JointData {
    int rigidA, rigidB;
    Vec3 localAnchorA, localAnchorB;
    Quat restRelative;
    Vec3 rotMin, rotMax, posMin, posMax;
    Quat restJointOri;
    uint8_t skip, weldCandidate;
} JointData;
typedef struct CounterWeight { int bodyA, bodyB; Vec3 localOffset; Quat restRelative; float massB, totalInertia; } CounterWeight;
typedef struct Collider { int bodyIndex; Vec3 center, axisHalf; float radius; } Collider;
typedef struct PhysicsStats {
    int dynamicBodies, kinematicBodies, joints, steps;
    float maxLinearSpeed, maxAngularSpeed, maxJointPositionError, maxJointAngleViolation, maxPenetration, maxDisplacement, gravity;
    int finite, nonFiniteRecoveries, worstPositionJoint, worstAngleJoint;
} PhysicsStats;

typedef struct PhysicsWorld {
    const PmxModel *model;
    PhysicsBody *bodies; int bodyCount, bodyCap;
    JointData *joints; int jointCount, jointCap;
    Collider *colliders; int colliderCount, colliderCap;
    Vec3 *targetPos; Quat *targetOri; uint8_t *hasTarget;
    Vec3 *collisionShift; float *mode2BoxRotUsed; float *mode2LegRotUsed; float *mode2HairRotUsed; Vec3 *collideRot; Vec3 *jointRot;
    CounterWeight *counterWeights; int counterCount, counterCap;
    int *absorbedBy;
    float springLinear, springAngular, collisionSoftness, gravityY;
    int iterations, angleCleanupPasses, collisionEnabled;
    int mode2CollisionMask; float mode2MinDepth, mode2AngleScale, hairCollisionPad, mode2HairAngleScale, mode2BoxMaxRotPerStep;
    float hairClothGap;                  /* back hair <-> garment surface clearance in PMX units (default 0.36 = 3 cm; 1 cm ~= 0.12) */
    float mode2LegMaxRotPerStep;
    float mode2HairMaxRotPerStep;
    float mode1SampleScale, mode1MaxPush;
    int hairCollisionSamples;
    int finalCollisionPasses, finalCleanupPasses;
    int finalPositionPasses;
    int finalAnchoredPasses;
    int steps, nonFiniteRecoveries;
    /* Robin-style particle secondary motion: positions are the state, bone rotations are fitted
       from particle directions (no angular velocity feedback -> no twitch limit cycles). */
    int nPart;
    int32_t *pPar, *pBone, *pDepth;      /* parent particle, bone, depth (par < p) */
    uint8_t *pIsTail;                    /* particle targets the bone tail */
    uint8_t *pHasGrav;                   /* gravity enabled (0 for pinned front braids) */
    uint8_t *pHair;                      /* hair-kind particle (extra numeric damping) */
    float *pDamp, *pPull, *pMaxlen, *pRestLen;
    float (*px)[3], (*pxp)[3], (*pa)[3]; /* current / previous / animated target */
    int *hPart, *tPart;                  /* per body: head / tail particle (-1 none) */
    int *bodyOfPart;                     /* particle -> body index */
    int *kidsOff, *kids;                 /* per body: direct dynamic children (body indices) */
    int nPair;                          /* seam welds: particles from different garment chains whose
                                           boxes overlap at rest (keeps the outfit one piece) */
    int32_t *pairA, *pairB; float *pairLen;
    float (*pairRest)[3];               /* rest offset (B - A) held by each weld */
    float (*animPos)[3]; Quat *animRot;  /* per-bone FK snapshot (immutable during bake) */
    float (*posePos)[3]; Quat *poseRot;  /* working pose: init from FK, bake overwrites */
    float (*tailLoc)[3];                 /* per-bone rest tail offset (bone local) */
    Vec3 *boneToCenterRest;              /* per body: body rest centre - bone rest position */
    Vec3 *capAxisRest;                   /* per body: capsule half axis in body rest frame */
    uint8_t *boneDynamic;                /* bone index -> has particle-backed body (1/0) */
    int *bodyOfBone;                     /* bone index -> particle-backed body (-1 none) */
    int poseReady;                       /* poseRot/posePos hold a baked dynamic pose */
    /* Robin spring-group tuning (mirrors springs.PARAMS groups of the reference pack):
       maxlen is a cone leash 2*rest*sin(cone/2), bend is relative-velocity damping. */
    uint8_t *pGroup;                     /* spring class of each particle */
    float *pCone;                        /* per-particle cone half-angle limit (deg) used for maxlen */
    float *pBend;                        /* per-substep relative-velocity damping loss */
    float *pGravK;                       /* gravity scale relative to gravityY */
    float (*paOld)[3];                   /* previous frame animation targets (bend damping) */
} PhysicsWorld;

int physics_init(PhysicsWorld *w, const PmxModel *m, char *info, size_t infoCap);
void physics_free(PhysicsWorld *w);
void physics_reset(PhysicsWorld *w);
void physics_set_collision_softness(PhysicsWorld *w, float s);
void physics_set_mode2_collision(PhysicsWorld *w, int mask, float minDepth, float angleScale);
void physics_set_hair_collision(PhysicsWorld *w, float pad, float angleScale);
void physics_step(PhysicsWorld *w, float dt);
void physics_sync_kinematics(PhysicsWorld *w, const Quat *boneRot, const Vec3 *bonePos, const Vec3 *boneRest, int boneCount);
PhysicsStats physics_stats(const PhysicsWorld *w);
int physics_mask_collides(const PhysicsBody *a, const PhysicsBody *b);
#endif
