#pragma once
#include "mycommon.h"
#include "mymath.h"

class Camera {
public:
    enum class Mode {
        FirstPerson,
        Arcball
    };

    enum class ProjectionMode {
        Perspective = 0,
        Orthographic = 1
    };

public:
    Camera();
    ~Camera();

    void        SetViewport(const ivec4& viewport);
    void        SetFovY(const float fovy);
    void        SetViewPlanes(const float nearZ, const float farZ);
    void        SetZoom(const float zoom, const bool reset = false);
    void        SetPosition(const vec3& pos);

    void            SwitchMode(Mode mode);
    Mode            GetMode() const { return mMode; }

    void            SetProjectionMode(ProjectionMode mode);
    ProjectionMode  GetProjectionMode() const { return mProjMode; }
    bool            IsOrthographic() const { return mProjMode == ProjectionMode::Orthographic; }
    float           GetOrthoHalfHeight() const;

    void        InitArcball(const vec3& pos, const vec3& target);
    void        InitOrbit(const vec3& target, float distance, float yawDeg, float pitchDeg);
    void        SetOrbitAngles(float yawDeg, float pitchDeg);
    void        StepOrbitAngles(float deltaYawDeg, float deltaPitchDeg);
    void        SetTarget(const vec3& target);
    void        SetTargetAndDistance(const vec3& target, float distance);
    float       ComputeFitDistanceForBox(const AABBox& box, float yawDeg, float pitchDeg, float paddingFactor = 1.12f) const;
    void        FrameBox(const AABBox& box, float yawDeg, float pitchDeg, float paddingFactor = 1.12f);
    static float WrapYawDeg(float yawDeg);
    static float GetMaxPitchDeg();
    void        LookAt(const vec3& pos, const vec3& target);

    void        Move(const float side, const float direction);
    void        FlyMove(const float right, const float up, const float forward);
    void        FlyLook(const float deltaYawDeg, const float deltaPitchDeg);
    void        Pan(const float dxWorld, const float dyWorld);
    void        Dolly(const float factor, const float minDist, const float maxDist);
    void        Rotate(const float angleX, const float angleY);

    float       GetNearPlane() const;
    float       GetFarPlane() const;
    float       GetAspect() const;
    float       GetFovY() const;
    float       GetZoom() const;
    float       GetDistance() const { return mZoom; }
    float       GetYawDeg() const;
    float       GetPitchDeg() const;

    const mat4& GetProjection() const;
    const mat4& GetTransform() const;

    const vec3& GetPosition() const;
    const vec3& GetTarget() const { return mTarget; }
    const vec3& GetDirection() const;
    const vec3  GetUp() const;
    const vec3  GetSide() const;

private:
    void        SyncAnglesFromDirection();
    void        UpdateFromOrbit();
    void        MakeProjection();
    void        MakeTransform();

private:
    Mode            mMode;
    ProjectionMode  mProjMode;
    ivec4       mViewport;
    float       mFovY;
    float       mNearZ;
    float       mFarZ;
    float       mZoom;
    float       mYaw;       // radians
    float       mPitch;     // radians, clamped to [-88 deg, +88 deg]
    vec3        mTarget;
    vec3        mPosition;
    vec3        mDirection;
    quat        mRotation;
    mat4        mProjection;
    mat4        mTransform;
};
