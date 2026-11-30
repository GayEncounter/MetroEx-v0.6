#include "camera.h"
#include <cmath>
#include <algorithm>

static const vec3 sCameraUp(0.0f, 1.0f, 0.0f);
static const float kMaxPitchDeg = 89.5f;
static const float kMaxPitchRad = Deg2Rad(kMaxPitchDeg);

Camera::Camera()
    : mMode(Camera::Mode::Arcball)
    , mProjMode(Camera::ProjectionMode::Perspective)
    , mViewport(0, 0, 800, 600)
    , mFovY(55.0f)
    , mNearZ(0.05f)
    , mFarZ(1000.0f)
    , mZoom(2.0f)
    , mYaw(Deg2Rad(35.0f))
    , mPitch(Deg2Rad(22.0f))
    , mTarget(0.0f, 0.0f, 0.0f)
    , mPosition(0.0f, 0.0f, 2.0f)
    , mDirection(0.0f, 0.0f, -1.0f)
{
    this->UpdateFromOrbit();
    this->MakeProjection();
}

Camera::~Camera() {
}

void Camera::SetViewport(const ivec4& viewport) {
    mViewport = viewport;
    this->MakeProjection();
}

void Camera::SetFovY(const float fovy) {
    mFovY = fovy;
    this->MakeProjection();
}

void Camera::SetViewPlanes(const float nearZ, const float farZ) {
    mNearZ = (nearZ > 0.0005f) ? nearZ : 0.0005f;
    mFarZ = (farZ > mNearZ + 1.0f) ? farZ : (mNearZ + 100.0f);
    this->MakeProjection();
}

void Camera::SetZoom(const float zoom, const bool) {
    float clamped = (zoom > 0.01f) ? zoom : 0.01f;
    if (mZoom != clamped) {
        mZoom = clamped;
        this->UpdateFromOrbit();
    } else if (mProjMode == ProjectionMode::Orthographic) {
        this->MakeProjection();
    }
}

void Camera::SetPosition(const vec3& pos) {
    mPosition = pos;
    mTarget = mPosition + mDirection * mZoom;
    this->MakeTransform();
}

void Camera::SwitchMode(Mode mode) {
    mMode = mode;
}

void Camera::SetProjectionMode(ProjectionMode mode) {
    if (mProjMode != mode) {
        mProjMode = mode;
        this->MakeProjection();
    }
}

float Camera::GetOrthoHalfHeight() const {
    return (std::max)(0.005f, mZoom * std::tanf(Deg2Rad(mFovY) * 0.5f));
}

float Camera::WrapYawDeg(float yawDeg) {
    if (!std::isfinite(yawDeg)) {
        return 0.0f;
    }
    float w = std::fmodf(yawDeg, 360.0f);
    if (w > 180.0f) {
        w -= 360.0f;
    } else if (w <= -180.0f) {
        w += 360.0f;
    }
    if (std::fabs(w) < 1e-6f) {
        w = 0.0f;
    }
    return w;
}

float Camera::GetMaxPitchDeg() {
    return kMaxPitchDeg;
}

void Camera::InitOrbit(const vec3& target, float distance, float yawDeg, float pitchDeg) {
    mTarget = target;
    mZoom = (distance > 0.01f) ? distance : 0.01f;
    mYaw = Deg2Rad(WrapYawDeg(yawDeg));
    mPitch = (std::max)(-kMaxPitchRad, (std::min)(kMaxPitchRad, Deg2Rad(pitchDeg)));
    this->UpdateFromOrbit();
}

void Camera::SetOrbitAngles(float yawDeg, float pitchDeg) {
    mMode = Camera::Mode::Arcball;
    mYaw = Deg2Rad(WrapYawDeg(yawDeg));
    mPitch = (std::max)(-kMaxPitchRad, (std::min)(kMaxPitchRad, Deg2Rad(pitchDeg)));
    this->UpdateFromOrbit();
}

void Camera::StepOrbitAngles(float deltaYawDeg, float deltaPitchDeg) {
    mMode = Camera::Mode::Arcball;
    if (deltaYawDeg != 0.0f && std::isfinite(deltaYawDeg)) {
        const float nextYawDeg = WrapYawDeg(Rad2Deg(mYaw) + deltaYawDeg);
        mYaw = Deg2Rad(nextYawDeg);
    }
    if (deltaPitchDeg != 0.0f && std::isfinite(deltaPitchDeg)) {
        const float nextPitchDeg = Rad2Deg(mPitch) + deltaPitchDeg;
        mPitch = (std::max)(-kMaxPitchRad, (std::min)(kMaxPitchRad, Deg2Rad(nextPitchDeg)));
    }
    this->UpdateFromOrbit();
}

void Camera::SetTarget(const vec3& target) {
    mTarget = target;
    this->UpdateFromOrbit();
}

void Camera::SetTargetAndDistance(const vec3& target, float distance) {
    mTarget = target;
    mZoom = (distance > 0.01f) ? distance : 0.01f;
    this->UpdateFromOrbit();
}

float Camera::ComputeFitDistanceForBox(const AABBox& box, float yawDeg, float pitchDeg, float paddingFactor) const {
    vec3 ext = box.Extent();
    if (!std::isfinite(ext.x) || !std::isfinite(ext.y) || !std::isfinite(ext.z) ||
        ext.x < 0.0f || ext.y < 0.0f || ext.z < 0.0f) {
        return 1.5f;
    }
    ext.x = (std::max)(0.002f, ext.x);
    ext.y = (std::max)(0.002f, ext.y);
    ext.z = (std::max)(0.002f, ext.z);

    const float pad = (std::max)(1.01f, paddingFactor);
    const float tanHalfFovY = (std::max)(1e-4f, std::tanf(Deg2Rad(mFovY) * 0.5f));
    const float aspect = (std::max)(0.1f, this->GetAspect());
    const float tanHalfFovX = tanHalfFovY * aspect;

    const float yawRad = Deg2Rad(WrapYawDeg(yawDeg));
    const float pitchRad = (std::max)(-kMaxPitchRad, (std::min)(kMaxPitchRad, Deg2Rad(pitchDeg)));
    const float cp = std::cosf(pitchRad);
    const vec3 offset(std::sinf(yawRad) * cp, std::sinf(pitchRad), std::cosf(yawRad) * cp);
    const vec3 forward = Normalize(-offset);
    vec3 right = Cross(forward, sCameraUp);
    const float rLen = Length(right);
    right = (rLen > 1e-6f) ? (right / rLen) : vec3(1.0f, 0.0f, 0.0f);
    const vec3 up = Cross(right, forward);

    const bool isOrtho = (mProjMode == ProjectionMode::Orthographic);
    float reqDist = 0.05f;

    for (int sx = -1; sx <= 1; sx += 2) {
        for (int sy = -1; sy <= 1; sy += 2) {
            for (int sz = -1; sz <= 1; sz += 2) {
                const vec3 d(sx * ext.x, sy * ext.y, sz * ext.z);
                const float projX = std::fabs(Dot(d, right));
                const float projY = std::fabs(Dot(d, up));
                const float depthOff = isOrtho ? 0.0f : Dot(d, offset);

                const float dH = depthOff + (projY * pad) / tanHalfFovY;
                const float dW = depthOff + (projX * pad) / tanHalfFovX;
                const float dMin = isOrtho ? 0.02f : (depthOff + 0.03f);
                reqDist = (std::max)(reqDist, (std::max)(dMin, (std::max)(dH, dW)));
            }
        }
    }

    return reqDist;
}

void Camera::FrameBox(const AABBox& box, float yawDeg, float pitchDeg, float paddingFactor) {
    vec3 center = box.Center();
    if (!std::isfinite(center.x) || !std::isfinite(center.y) || !std::isfinite(center.z)) {
        center = vec3(0.0f);
    }
    const float dist = this->ComputeFitDistanceForBox(box, yawDeg, pitchDeg, paddingFactor);
    mMode = Camera::Mode::Arcball;
    this->InitOrbit(center, dist, yawDeg, pitchDeg);
}

void Camera::InitArcball(const vec3& pos, const vec3& target) {
    mTarget = target;
    vec3 diff = target - pos;
    float dist = Length(diff);
    if (dist < 0.001f) {
        dist = 1.0f;
        mDirection = vec3(0.0f, 0.0f, -1.0f);
    } else {
        mDirection = diff / dist;
    }
    mZoom = dist;
    mPosition = pos;
    this->SyncAnglesFromDirection();
    this->MakeTransform();
    if (mProjMode == ProjectionMode::Orthographic) {
        this->MakeProjection();
    }
}

void Camera::LookAt(const vec3& pos, const vec3& target) {
    this->InitArcball(pos, target);
}

void Camera::Move(const float side, const float direction) {
    this->FlyMove(side, 0.0f, direction);
}

void Camera::FlyMove(const float right, const float up, const float forward) {
    vec3 sideVec = this->GetSide();
    vec3 upVec = this->GetUp();
    vec3 delta = sideVec * right + upVec * up + mDirection * forward;
    mPosition += delta;
    mTarget += delta;
    this->MakeTransform();
}

void Camera::FlyLook(const float deltaYawDeg, const float deltaPitchDeg) {
    const float dy = std::isfinite(deltaYawDeg) ? deltaYawDeg : 0.0f;
    const float dp = std::isfinite(deltaPitchDeg) ? deltaPitchDeg : 0.0f;
    mYaw = Deg2Rad(WrapYawDeg(Rad2Deg(mYaw) + dy));
    mPitch = (std::max)(-kMaxPitchRad, (std::min)(kMaxPitchRad, mPitch + Deg2Rad(dp)));

    // Direction from yaw & pitch (camera looks along -offset)
    const float cp = std::cosf(mPitch);
    vec3 offset(std::sinf(mYaw) * cp, std::sinf(mPitch), std::cosf(mYaw) * cp);
    mDirection = normalize(-offset);
    mTarget = mPosition + mDirection * mZoom;
    this->MakeTransform();
}

void Camera::Pan(const float dxWorld, const float dyWorld) {
    vec3 delta = this->GetSide() * dxWorld + this->GetUp() * dyWorld;
    mTarget += delta;
    mPosition += delta;
    this->MakeTransform();
}

void Camera::Dolly(const float factor, const float minDist, const float maxDist) {
    float nextDist = mZoom * factor;
    if (nextDist < minDist) nextDist = minDist;
    if (nextDist > maxDist) nextDist = maxDist;
    mZoom = nextDist;
    this->UpdateFromOrbit();
}

void Camera::Rotate(const float angleX, const float angleY) {
    if (Camera::Mode::FirstPerson == mMode) {
        this->FlyLook(angleX, angleY);
    } else {
        mYaw += Deg2Rad(angleX);
        mPitch = (std::max)(-kMaxPitchRad, (std::min)(kMaxPitchRad, mPitch - Deg2Rad(angleY)));
        this->UpdateFromOrbit();
    }
}

void Camera::SyncAnglesFromDirection() {
    // offset = pos - target = -mDirection
    vec3 off = normalize(-mDirection);
    float yClamped = (std::max)(-0.999f, (std::min)(0.999f, off.y));
    mPitch = std::asinf(yClamped);
    mYaw = std::atan2f(off.x, off.z);
}

void Camera::UpdateFromOrbit() {
    const float cp = std::cosf(mPitch);
    vec3 offset(std::sinf(mYaw) * cp, std::sinf(mPitch), std::cosf(mYaw) * cp);
    mPosition = mTarget + offset * mZoom;
    mDirection = normalize(mTarget - mPosition);
    this->MakeTransform();
    if (mProjMode == ProjectionMode::Orthographic) {
        this->MakeProjection();
    }
}

float Camera::GetNearPlane() const {
    return mNearZ;
}

float Camera::GetFarPlane() const {
    return mFarZ;
}

float Camera::GetAspect() const {
    const int w = mViewport.z - mViewport.x;
    const int h = mViewport.w - mViewport.y;
    if (w <= 0 || h <= 0) return 1.0f;
    return scast<float>(w) / scast<float>(h);
}

float Camera::GetFovY() const {
    return mFovY;
}

float Camera::GetZoom() const {
    return mZoom;
}

float Camera::GetYawDeg() const {
    return Rad2Deg(mYaw);
}

float Camera::GetPitchDeg() const {
    return Rad2Deg(mPitch);
}

const mat4& Camera::GetProjection() const {
    return mProjection;
}

const mat4& Camera::GetTransform() const {
    return mTransform;
}

const vec3& Camera::GetPosition() const {
    return mPosition;
}

const vec3& Camera::GetDirection() const {
    return mDirection;
}

const vec3 Camera::GetUp() const {
    return vec3(mTransform[0][1], mTransform[1][1], mTransform[2][1]);
}

const vec3 Camera::GetSide() const {
    return vec3(mTransform[0][0], mTransform[1][0], mTransform[2][0]);
}

void Camera::MakeProjection() {
    const float aspect = this->GetAspect();
    if (mProjMode == ProjectionMode::Orthographic) {
        const float halfH = this->GetOrthoHalfHeight();
        const float halfW = halfH * aspect;
        const float orthoDepth = (std::max)(mFarZ, mZoom * 4.0f + 50.0f);
        mProjection = MatOrtho(-halfW, halfW, -halfH, halfH, -orthoDepth, orthoDepth);
    } else {
        mProjection = MatPerspective(Deg2Rad(mFovY), aspect, mNearZ, mFarZ);
    }
}

void Camera::MakeTransform() {
    mTransform = MatLookAt(mPosition, mPosition + mDirection, sCameraUp);
}
