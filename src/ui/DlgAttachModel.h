#pragma once
#include "mycommon.h"
#include "core/AppSession.h"
#include "metro/MetroFileSystem.h"
#include "metro/MetroModel.h"
#include "metro/MetroSkeleton.h"
#include "metro/MetroPoseEvaluator.h"
#include "ui/RenderPanel.h"
#include "ui/UIHelpers.h"

#include <cmath>
#include <vcclr.h>

namespace MetroEX {
    using namespace System;
    using namespace System::Windows::Forms;
    using namespace System::Drawing;
    using namespace System::Drawing::Drawing2D;
    using namespace System::Collections::Generic;

    public ref struct AttachTargetOption {
        int     Kind;   // 0=Root/Co-Animated, 1=Bone, 2=Locator, 3=AuxBone
        int     Index;  // index inside target array (-1 for Root)
        String^ Label;
        String^ ShortName;
        String^ ParentName;

        AttachTargetOption(int k, int i, String^ lbl, String^ shortName, String^ parentName)
            : Kind(k), Index(i), Label(lbl), ShortName(shortName), ParentName(parentName) {}
        AttachTargetOption(int k, int i, String^ lbl)
            : Kind(k), Index(i), Label(lbl), ShortName(lbl), ParentName(String::Empty) {}
        virtual String^ ToString() override { return Label; }
    };

    struct SkeletonPickerNode {
        int         kind;       // 0=Root, 1=Bone, 2=Locator, 3=AuxBone
        int         index;
        int         parentBoneIdx;
        BoneSection section;
        vec3        pos;
        CharString  name;
        CharString  parentName;
        float       screenX;
        float       screenY;
        float       depth;
        bool        visible;
        bool        userHidden;
    };

    struct SkeletonPickerEdge {
        int a;
        int b;
        BoneSection section;
    };

    struct SkeletonPickerSnapshot {
        MyArray<SkeletonPickerNode> nodes;
        MyArray<SkeletonPickerEdge> edges;
        vec3                        center = vec3(0.0f);
        float                       radius = 1.0f;
        float                       defaultFrontYaw = 0.0f;
        bool                        hasSkeleton = false;
        vec3                        bboxMin = vec3(-0.4f);
        vec3                        bboxMax = vec3(0.4f);
    };

    static Color SectionColorNet(const BoneSection sec) {
        switch (sec) {
            case BoneSection::RootPelvis:  return Color::FromArgb(232, 145,  45);
            case BoneSection::SpineTorso:  return Color::FromArgb(224, 196,  76);
            case BoneSection::Head:        return Color::FromArgb( 86, 180, 233);
            case BoneSection::Face:        return Color::FromArgb( 64, 212, 196);
            case BoneSection::LeftArm:     return Color::FromArgb( 88, 200, 118);
            case BoneSection::RightArm:    return Color::FromArgb(242, 128,  72);
            case BoneSection::Legs:        return Color::FromArgb(168, 122, 232);
            case BoneSection::LocatorsAux: return Color::FromArgb(232, 112, 178);
            default:                       return Color::FromArgb(148, 156, 170);
        }
    }

    static SkeletonPickerSnapshot* BuildSkeletonSnapshot(const MetroModel* hostModel, const EvaluatedPose* livePose) {
        SkeletonPickerSnapshot* snap = new SkeletonPickerSnapshot();
        if (!hostModel) {
            return snap;
        }
        const AABBox& bb = hostModel->GetBBox();
        if (bb.minimum.x <= bb.maximum.x) {
            snap->bboxMin = bb.minimum;
            snap->bboxMax = bb.maximum;
        }

        // Always include Root Origin node at index 0
        SkeletonPickerNode rootNode = {};
        rootNode.kind = 0;
        rootNode.index = -1;
        rootNode.parentBoneIdx = -1;
        rootNode.section = BoneSection::RootPelvis;
        rootNode.pos = vec3(0.0f);
        rootNode.name = "ROOT (0,0,0)";
        snap->nodes.push_back(rootNode);

        if (hostModel->IsAnimated() && hostModel->GetSkeleton()) {
            const MetroSkeleton* skel = hostModel->GetSkeleton();
            EvaluatedPose fallbackPose;
            const EvaluatedPose* pose = livePose;
            if (!pose || pose->numBones == 0) {
                MetroPoseEvaluator::EvaluateBindPose(skel, fallbackPose);
                pose = &fallbackPose;
            }
            snap->hasSkeleton = (pose->numBones > 0);

            AABBox pts;
            pts.Reset();
            const size_t numBones = (std::min)(pose->numBones, skel->GetNumBones());
            const int boneOffset = scast<int>(snap->nodes.size());
            for (size_t i = 0; i < numBones; ++i) {
                SkeletonPickerNode n = {};
                n.kind = 1;
                n.index = scast<int>(i);
                const size_t pIdx = skel->GetBoneParentIdx(i);
                n.parentBoneIdx = (pIdx != MetroBone::InvalidIdx && pIdx < numBones) ? scast<int>(pIdx) : -1;
                n.section = skel->GetBoneSection(i);
                n.pos = vec3(pose->worldPose[i][3]);
                n.name = skel->GetBoneName(i);
                if (n.parentBoneIdx >= 0) {
                    n.parentName = skel->GetBoneName(scast<size_t>(n.parentBoneIdx));
                }
                pts.Absorb(n.pos);
                snap->nodes.push_back(n);
            }
            for (size_t i = 0; i < numBones; ++i) {
                const int pIdx = snap->nodes[boneOffset + scast<int>(i)].parentBoneIdx;
                if (pIdx >= 0) {
                    SkeletonPickerEdge e;
                    e.a = boneOffset + pIdx;
                    e.b = boneOffset + scast<int>(i);
                    e.section = snap->nodes[e.b].section;
                    snap->edges.push_back(e);
                }
            }

            const auto& locs = skel->GetLocators();
            const size_t numLocs = (std::min)(locs.size(), pose->locatorWorldPose.size());
            for (size_t l = 0; l < numLocs; ++l) {
                SkeletonPickerNode n = {};
                n.kind = 2;
                n.index = scast<int>(l);
                n.parentBoneIdx = -1;
                n.section = BoneSection::LocatorsAux;
                n.pos = vec3(pose->locatorWorldPose[l][3]);
                n.name = locs[l].name;
                n.parentName = locs[l].parent.empty() ? "root" : locs[l].parent;
                snap->nodes.push_back(n);
            }

            const auto& auxs = skel->GetAuxBones();
            const size_t numAux = (std::min)(auxs.size(), pose->auxWorldPose.size());
            for (size_t a = 0; a < numAux; ++a) {
                SkeletonPickerNode n = {};
                n.kind = 3;
                n.index = scast<int>(a);
                n.parentBoneIdx = -1;
                n.section = BoneSection::LocatorsAux;
                n.pos = vec3(pose->auxWorldPose[a][3]);
                n.name = auxs[a].name;
                n.parentName = auxs[a].parent.empty() ? "root" : auxs[a].parent;
                snap->nodes.push_back(n);
            }

            // Compute framing center/radius strictly from skeleton bones so distant look-at locators never shrink the silhouette
            if (pts.minimum.x <= pts.maximum.x) {
                snap->center = (pts.minimum + pts.maximum) * 0.5f;
                const vec3 halfExt = (pts.maximum - pts.minimum) * 0.5f;
                const float maxAxis = (std::max)(halfExt.x, (std::max)(halfExt.y, halfExt.z));
                snap->radius = (std::isfinite(maxAxis) && maxAxis > 0.05f) ? (maxAxis * 1.12f) : 0.6f;
                // In Metro swizzled space, standing characters span wider across Z (shoulders) than X (chest depth)
                snap->defaultFrontYaw = (halfExt.z > halfExt.x * 1.15f) ? 90.0f : 0.0f;
            }
        } else {
            snap->center = (snap->bboxMin + snap->bboxMax) * 0.5f;
            const vec3 halfExt = (snap->bboxMax - snap->bboxMin) * 0.5f;
            const float maxAxis = (std::max)(halfExt.x, (std::max)(halfExt.y, halfExt.z));
            snap->radius = (std::isfinite(maxAxis) && maxAxis > 0.05f) ? (maxAxis * 1.15f) : 0.6f;
            snap->defaultFrontYaw = (halfExt.z > halfExt.x * 1.15f) ? 90.0f : 0.0f;
        }
        return snap;
    }

    // =========================================================================
    // Interactive 3D-projected Skeleton / Locator Picker Canvas
    // LMB drag: orbit 360 deg | Wheel: zoom | Click node: select attachment spot
    // =========================================================================
    public ref class SkeletonPickerCanvas : public System::Windows::Forms::Panel {
    public:
        event System::Action<int, int>^ TargetPicked;

        SkeletonPickerCanvas(const MetroModel* hostModel, const EvaluatedPose* livePose) {
            this->SetStyle(ControlStyles::AllPaintingInWmPaint |
                           ControlStyles::UserPaint |
                           ControlStyles::OptimizedDoubleBuffer |
                           ControlStyles::ResizeRedraw, true);
            this->BackColor = MetroEXControls::MetroTheme::SurfaceInput;
            this->Cursor = Cursors::Cross;
            mSnap = BuildSkeletonSnapshot(hostModel, livePose);
            mYawDeg = mSnap ? mSnap->defaultFrontYaw : 0.0f;
            mPitchDeg = 6.0f;
            mZoom = 1.0f;
            mPanX = 0.0f;
            mPanY = 0.0f;
            mFilterKind = -1; // -1 = All
            mVisibleLayerMask = 0xFFFFu; // bits 0..7=BoneSection, bit 8=Locators, bit 9=Aux, bit 10=Root
            mSelectedKind = 0;
            mSelectedIdx = -1;
            mHoverNodeArrIdx = -1;
            mContextNodeArrIdx = -1;
            mDragging = false;
            mPanning = false;
            mMovedDist = 0.0f;
            mFontTag = gcnew System::Drawing::Font(L"Consolas", 8.0f, FontStyle::Bold);
            mFontHint = gcnew System::Drawing::Font(L"Segoe UI", 7.5f, FontStyle::Regular);

            mCtxMenu = gcnew System::Windows::Forms::ContextMenuStrip();
            mCtxMenu->Name = L"ctxSkeletonCanvas";
            mCtxHideNode = gcnew ToolStripMenuItem();
            mCtxHideNode->Click += gcnew EventHandler(this, &SkeletonPickerCanvas::OnCtxHideNode);
            mCtxHideSec = gcnew ToolStripMenuItem();
            mCtxHideSec->Click += gcnew EventHandler(this, &SkeletonPickerCanvas::OnCtxHideSection);
            mCtxIsolateSec = gcnew ToolStripMenuItem();
            mCtxIsolateSec->Click += gcnew EventHandler(this, &SkeletonPickerCanvas::OnCtxIsolateSection);
            mCtxShowAll = gcnew ToolStripMenuItem();
            mCtxShowAll->Click += gcnew EventHandler(this, &SkeletonPickerCanvas::OnCtxShowAll);
            mCtxCenter = gcnew ToolStripMenuItem();
            mCtxCenter->Click += gcnew EventHandler(this, &SkeletonPickerCanvas::OnCtxCenterView);
            mCtxMenu->Items->Add(mCtxHideNode);
            mCtxMenu->Items->Add(mCtxHideSec);
            mCtxMenu->Items->Add(mCtxIsolateSec);
            mCtxMenu->Items->Add(gcnew ToolStripSeparator());
            mCtxMenu->Items->Add(mCtxShowAll);
            mCtxMenu->Items->Add(mCtxCenter);
            MetroEXControls::MetroTheme::StyleContextMenu(mCtxMenu);
        }

        ~SkeletonPickerCanvas() {
            this->!SkeletonPickerCanvas();
        }
        !SkeletonPickerCanvas() {
            if (mSnap) {
                delete mSnap;
                mSnap = nullptr;
            }
            if (mFontTag) {
                delete mFontTag;
                mFontTag = nullptr;
            }
            if (mFontHint) {
                delete mFontHint;
                mFontHint = nullptr;
            }
            if (mCtxMenu) {
                delete mCtxMenu;
                mCtxMenu = nullptr;
            }
        }

        void SetSelectedTarget(int kind, int idx) {
            if (mSelectedKind != kind || mSelectedIdx != idx) {
                mSelectedKind = kind;
                mSelectedIdx = idx;
                this->Invalidate();
            }
        }

        void SetFilterKind(int filterKind) {
            if (mFilterKind != filterKind) {
                mFilterKind = filterKind;
                this->Invalidate();
            }
        }

        void SetViewAngles(float yawDeg, float pitchDeg) {
            mYawDeg = yawDeg;
            mPitchDeg = pitchDeg;
            this->Invalidate();
        }

        void ResetViewPreset(int preset) {
            const float baseYaw = mSnap ? mSnap->defaultFrontYaw : 0.0f;
            mZoom = 1.0f;
            mPanX = 0.0f;
            mPanY = 0.0f;
            mPitchDeg = 6.0f;
            if (preset == 0) {
                mYawDeg = baseYaw;
            } else if (preset == 1) {
                mYawDeg = baseYaw - 90.0f;
            } else {
                mYawDeg = baseYaw + 180.0f;
            }
            this->Invalidate();
        }

        void CenterView() {
            mZoom = 1.0f;
            mPanX = 0.0f;
            mPanY = 0.0f;
            this->Invalidate();
        }

        void ZoomByDelta(int delta, Point clientPt) {
            if (delta == 0) return;
            const float factor = (delta > 0) ? 1.18f : (1.0f / 1.18f);
            const float newZoom = Clamp(mZoom * factor, 0.40f, 6.5f);
            const float prevZoom = (mZoom > 0.01f) ? mZoom : 0.01f;
            const float ratio = newZoom / prevZoom;
            // Zoom smoothly toward mouse cursor position
            const float cx = this->ClientSize.Width * 0.5f;
            const float cy = this->ClientSize.Height * 0.52f;
            const float relX = scast<float>(clientPt.X) - cx - mPanX;
            const float relY = scast<float>(clientPt.Y) - cy - mPanY;
            mPanX -= relX * (ratio - 1.0f);
            mPanY -= relY * (ratio - 1.0f);
            mZoom = newZoom;
            this->Invalidate();
        }

        uint32_t GetVisibleLayerMask() { return mVisibleLayerMask; }

        void SetVisibleLayerMask(uint32_t mask) {
            if (mVisibleLayerMask != mask) {
                mVisibleLayerMask = mask;
                this->Invalidate();
            }
        }

        void ToggleLayerBit(int bit) {
            if (bit < 0 || bit > 15) return;
            mVisibleLayerMask ^= (1u << bit);
            this->Invalidate();
        }

        void HideSelectedNode() {
            if (!mSnap) return;
            for (size_t i = 0; i < mSnap->nodes.size(); ++i) {
                if (mSnap->nodes[i].kind == mSelectedKind && mSnap->nodes[i].index == mSelectedIdx) {
                    mSnap->nodes[i].userHidden = true;
                    break;
                }
            }
            this->Invalidate();
        }

        void ShowAllNodesAndLayers() {
            mVisibleLayerMask = 0xFFFFu;
            if (mSnap) {
                for (size_t i = 0; i < mSnap->nodes.size(); ++i) {
                    mSnap->nodes[i].userHidden = false;
                }
            }
            this->Invalidate();
        }

        int GetHiddenNodeCount() {
            if (!mSnap) return 0;
            int cnt = 0;
            for (size_t i = 0; i < mSnap->nodes.size(); ++i) {
                if (mSnap->nodes[i].userHidden) ++cnt;
            }
            return cnt;
        }

        static int LayerBitForNode(const SkeletonPickerNode& n) {
            if (n.kind == 0) return 10; // Root
            if (n.kind == 2) return 8;  // Locators
            if (n.kind == 3) return 9;  // Aux
            const int sec = scast<int>(n.section);
            return (sec >= 0 && sec <= 7) ? sec : 1;
        }

        static String^ LayerBitDisplayName(int bit) {
            switch (bit) {
                case 0: return MetroEXControls::UiStrings::T(L"Root / Pelvis", L"Корень / Таз");
                case 1: return MetroEXControls::UiStrings::T(L"Spine / Torso", L"Спина / Торс");
                case 2: return MetroEXControls::UiStrings::T(L"Head / Neck", L"Голова / Шея");
                case 3: return MetroEXControls::UiStrings::T(L"Face (Facial bones)", L"Лицо (мимические кости)");
                case 4: return MetroEXControls::UiStrings::T(L"Left Arm", L"Левая рука");
                case 5: return MetroEXControls::UiStrings::T(L"Right Arm", L"Правая рука");
                case 6: return MetroEXControls::UiStrings::T(L"Legs", L"Ноги");
                case 7: return MetroEXControls::UiStrings::T(L"Other / Gear bones", L"Прочие кости");
                case 8: return MetroEXControls::UiStrings::T(L"Locators (diamonds)", L"Локаторы (ромбы)");
                case 9: return MetroEXControls::UiStrings::T(L"Aux Bones (squares)", L"Aux-кости (квадраты)");
                default: return MetroEXControls::UiStrings::T(L"Root Origin", L"Корень (0,0,0)");
            }
        }

    protected:
        void ProjectPoint(const vec3& wp, float cx, float cy, float scale, float& outX, float& outY, float& outZ) {
            const vec3 p = wp - mSnap->center;
            const float yr = Deg2Rad(mYawDeg);
            const float pr = Deg2Rad(mPitchDeg);
            const float cyaw = std::cosf(yr), syaw = std::sinf(yr);
            const float cpitch = std::cosf(pr), spitch = std::sinf(pr);

            // Rotate around Y (yaw), then around X (pitch)
            const float x1 = p.x * cyaw + p.z * syaw;
            const float z1 = -p.x * syaw + p.z * cyaw;
            const float y2 = p.y * cpitch - z1 * spitch;
            const float z2 = p.y * spitch + z1 * cpitch;

            outX = cx + x1 * scale;
            outY = cy - y2 * scale;
            outZ = z2;
        }

        bool IsNodePickable(const SkeletonPickerNode& n) {
            if (n.userHidden) return false;
            const int bit = LayerBitForNode(n);
            if ((mVisibleLayerMask & (1u << bit)) == 0u) return false;
            if (mFilterKind < 0) return true;
            return n.kind == mFilterKind;
        }

        bool IsNodeVisibleForEdge(const SkeletonPickerNode& n) {
            if (n.userHidden) return false;
            const int bit = LayerBitForNode(n);
            return (mVisibleLayerMask & (1u << bit)) != 0u;
        }

        int HitTestNode(int mx, int my) {
            if (!mSnap) return -1;
            int bestIdx = -1;
            float bestDistSq = 15.0f * 15.0f;
            float bestDepth = -1e9f;
            for (size_t i = 0; i < mSnap->nodes.size(); ++i) {
                const SkeletonPickerNode& n = mSnap->nodes[i];
                if (!n.visible) continue;
                const float dx = n.screenX - scast<float>(mx);
                const float dy = n.screenY - scast<float>(my);
                const float d2 = dx * dx + dy * dy;
                // Slightly prioritize locators/aux when overlapping bones
                const float bias = (n.kind == 2 || n.kind == 3) ? 0.80f : 1.0f;
                const float effD2 = d2 * bias;
                if (effD2 < bestDistSq || (std::fabs(effD2 - bestDistSq) < 4.0f && n.depth > bestDepth)) {
                    bestDistSq = effD2;
                    bestDepth = n.depth;
                    bestIdx = scast<int>(i);
                }
            }
            return bestIdx;
        }

        virtual void OnPaint(PaintEventArgs^ e) override {
            Graphics^ g = e->Graphics;
            g->SmoothingMode = SmoothingMode::AntiAlias;
            System::Drawing::Rectangle rc = this->ClientRectangle;

            SolidBrush bgBr(MetroEXControls::MetroTheme::SurfaceInput);
            g->FillRectangle(%bgBr, rc);

            // Subtle Metro grid backdrop
            Pen gridPen(Color::FromArgb(30, 28, 24), 1.0f);
            for (int gx = 24; gx < rc.Width; gx += 28) {
                g->DrawLine(%gridPen, gx, 0, gx, rc.Height);
            }
            for (int gy = 24; gy < rc.Height; gy += 28) {
                g->DrawLine(%gridPen, 0, gy, rc.Width, gy);
            }

            if (mSnap && rc.Width > 20 && rc.Height > 20) {
                const float cx = rc.Width * 0.5f + mPanX;
                const float cy = rc.Height * 0.52f + mPanY;
                const float minDim = scast<float>((std::min)(rc.Width - 36, rc.Height - 44));
                const float scale = (minDim * 0.48f / (std::max)(0.05f, mSnap->radius)) * mZoom;

                // Project all nodes
                for (size_t i = 0; i < mSnap->nodes.size(); ++i) {
                    SkeletonPickerNode& n = mSnap->nodes[i];
                    ProjectPoint(n.pos, cx, cy, scale, n.screenX, n.screenY, n.depth);
                    n.visible = IsNodePickable(n);
                }

                // Draw static bounding box wireframe if host has no skeleton
                if (!mSnap->hasSkeleton) {
                    const vec3 mn = mSnap->bboxMin;
                    const vec3 mx = mSnap->bboxMax;
                    vec3 corners[8] = {
                        vec3(mn.x, mn.y, mn.z), vec3(mx.x, mn.y, mn.z),
                        vec3(mx.x, mx.y, mn.z), vec3(mn.x, mx.y, mn.z),
                        vec3(mn.x, mn.y, mx.z), vec3(mx.x, mn.y, mx.z),
                        vec3(mx.x, mx.y, mx.z), vec3(mn.x, mx.y, mx.z)
                    };
                    float sx[8], sy[8], sz[8];
                    for (int c = 0; c < 8; ++c) ProjectPoint(corners[c], cx, cy, scale, sx[c], sy[c], sz[c]);
                    static const int kEdges[12][2] = {
                        {0,1},{1,2},{2,3},{3,0},{4,5},{5,6},{6,7},{7,4},{0,4},{1,5},{2,6},{3,7}
                    };
                    Pen boxPen(Color::FromArgb(95, 108, 149, 173), 1.2f);
                    for (int ei = 0; ei < 12; ++ei) {
                        g->DrawLine(%boxPen, sx[kEdges[ei][0]], sy[kEdges[ei][0]], sx[kEdges[ei][1]], sy[kEdges[ei][1]]);
                    }
                }

                // 1. Draw skeleton sticks for visible bones only
                for (const SkeletonPickerEdge& edge : mSnap->edges) {
                    const SkeletonPickerNode& a = mSnap->nodes[edge.a];
                    const SkeletonPickerNode& b = mSnap->nodes[edge.b];
                    if (!IsNodeVisibleForEdge(a) || !IsNodeVisibleForEdge(b)) continue;
                    Color sc = SectionColorNet(edge.section);
                    const int alpha = (mFilterKind == 2 || mFilterKind == 3) ? 95 : 185;
                    Pen bonePen(Color::FromArgb(alpha, scast<int>(sc.R), scast<int>(sc.G), scast<int>(sc.B)), 1.8f);
                    g->DrawLine(%bonePen, a.screenX, a.screenY, b.screenX, b.screenY);
                }

                // 2. Draw pickable target markers (Root, Bones, Locators, Aux)
                int selectedArrIdx = -1;
                for (size_t i = 0; i < mSnap->nodes.size(); ++i) {
                    const SkeletonPickerNode& n = mSnap->nodes[i];
                    const bool isSel = (n.kind == mSelectedKind && n.index == mSelectedIdx);
                    if (isSel) selectedArrIdx = scast<int>(i);
                    if (!n.visible && !isSel) continue;

                    const float x = n.screenX;
                    const float y = n.screenY;
                    if (n.kind == 0) {
                        Pen rootPen(Color::FromArgb(200, 226, 124, 39), 1.3f);
                        g->DrawLine(%rootPen, x - 6, y, x + 6, y);
                        g->DrawLine(%rootPen, x, y - 6, x, y + 6);
                        g->DrawEllipse(%rootPen, x - 4, y - 4, 8.0f, 8.0f);
                    } else if (n.kind == 1) {
                        Color sc = SectionColorNet(n.section);
                        const float r = (n.section == BoneSection::Face) ? 2.1f : 2.9f;
                        SolidBrush bBr(Color::FromArgb(190, scast<int>(sc.R), scast<int>(sc.G), scast<int>(sc.B)));
                        g->FillEllipse(%bBr, x - r, y - r, r * 2.0f, r * 2.0f);
                    } else if (n.kind == 2) {
                        // Locator: crisp diamond
                        cli::array<PointF>^ pts = gcnew cli::array<PointF>(4) {
                            PointF(x, y - 4.8f), PointF(x + 4.8f, y),
                            PointF(x, y + 4.8f), PointF(x - 4.8f, y)
                        };
                        SolidBrush locBr(Color::FromArgb(225, 232, 112, 178));
                        Pen locPen(Color::FromArgb(255, 255, 200, 230), 1.0f);
                        g->FillPolygon(%locBr, pts);
                        g->DrawPolygon(%locPen, pts);
                    } else if (n.kind == 3) {
                        // Aux bone: crisp steel-cyan square
                        SolidBrush auxBr(Color::FromArgb(220, 96, 196, 240));
                        Pen auxPen(Color::FromArgb(255, 195, 236, 255), 1.0f);
                        g->FillRectangle(%auxBr, x - 3.5f, y - 3.5f, 7.0f, 7.0f);
                        g->DrawRectangle(%auxPen, x - 3.5f, y - 3.5f, 7.0f, 7.0f);
                    }
                }

                // 3. Draw hovered node ring
                if (mHoverNodeArrIdx >= 0 && scast<size_t>(mHoverNodeArrIdx) < mSnap->nodes.size()) {
                    const SkeletonPickerNode& hn = mSnap->nodes[mHoverNodeArrIdx];
                    Pen hPen(Color::FromArgb(230, 239, 234, 224), 1.4f);
                    g->DrawEllipse(%hPen, hn.screenX - 8.0f, hn.screenY - 8.0f, 16.0f, 16.0f);
                }

                // 4. Draw selected attachment target glowing burnt-amber tactical reticle + tag
                if (selectedArrIdx >= 0 && scast<size_t>(selectedArrIdx) < mSnap->nodes.size()) {
                    const SkeletonPickerNode& sn = mSnap->nodes[selectedArrIdx];
                    const float x = sn.screenX;
                    const float y = sn.screenY;

                    SolidBrush haloBr(Color::FromArgb(58, 226, 124, 39));
                    g->FillEllipse(%haloBr, x - 13.0f, y - 13.0f, 26.0f, 26.0f);

                    Pen selPen(MetroEXControls::MetroTheme::AccentHover, 2.0f);
                    g->DrawEllipse(%selPen, x - 9.0f, y - 9.0f, 18.0f, 18.0f);
                    g->DrawLine(%selPen, x - 14.0f, y, x - 6.0f, y);
                    g->DrawLine(%selPen, x + 6.0f, y, x + 14.0f, y);
                    g->DrawLine(%selPen, x, y - 14.0f, x, y - 6.0f);
                    g->DrawLine(%selPen, x, y + 6.0f, x, y + 14.0f);

                    SolidBrush coreBr(Color::FromArgb(255, 255, 240, 195));
                    g->FillEllipse(%coreBr, x - 3.0f, y - 3.0f, 6.0f, 6.0f);

                    String^ prefix = (sn.kind == 2) ? L"[LOC] " : ((sn.kind == 3) ? L"[AUX] " : ((sn.kind == 1) ? L"[BONE] " : L""));
                    String^ tagTxt = prefix + ToNetString(sn.name);
                    DrawFloatingTag(g, rc, x + 13.0f, y - 11.0f, tagTxt, MetroEXControls::MetroTheme::AccentPrimary, MetroEXControls::MetroTheme::AccentHover);
                }

                // 5. Hovered tooltip tag (if different from selected)
                if (mHoverNodeArrIdx >= 0 && mHoverNodeArrIdx != selectedArrIdx &&
                    scast<size_t>(mHoverNodeArrIdx) < mSnap->nodes.size()) {
                    const SkeletonPickerNode& hn = mSnap->nodes[mHoverNodeArrIdx];
                    String^ prefix = (hn.kind == 2) ? L"[LOC] " : ((hn.kind == 3) ? L"[AUX] " : ((hn.kind == 1) ? L"[BONE] " : L""));
                    String^ hTxt = prefix + ToNetString(hn.name);
                    if (!hn.parentName.empty()) {
                        hTxt += L" (" + ToNetString(hn.parentName) + L")";
                    }
                    DrawFloatingTag(g, rc, hn.screenX + 10.0f, hn.screenY + 8.0f, hTxt, MetroEXControls::MetroTheme::BorderStrong, MetroEXControls::MetroTheme::TextPrimary);
                }
            }

            // Bottom subtle instruction strip
            String^ hint = (mSnap && mSnap->hasSkeleton)
                ? MetroEXControls::UiStrings::T(
                    L"Click: Pick \u2022 LMB: Orbit \u2022 MMB: Pan \u2022 Wheel: Zoom \u2022 RMB: Hide",
                    L"Клик: выбор \u2022 ЛКМ: Поворот \u2022 СКМ: Сдвиг \u2022 Колесо: Зум \u2022 ПКМ: Скрыть")
                : MetroEXControls::UiStrings::T(
                    L"Static host (no skeleton) \u2022 Attaches to Root Origin (0,0,0)",
                    L"Статичная модель (без скелета) \u2022 Привязка к корню (0,0,0)");
            System::Drawing::Rectangle hintRc(6, rc.Height - 19, rc.Width - 12, 16);
            TextRenderer::DrawText(g, hint, mFontHint, hintRc, MetroEXControls::MetroTheme::TextMuted,
                TextFormatFlags::Left | TextFormatFlags::VerticalCenter | TextFormatFlags::EndEllipsis | TextFormatFlags::NoPrefix);

            Pen borderPen(MetroEXControls::MetroTheme::BorderStrong, 1.0f);
            g->DrawRectangle(%borderPen, 0, 0, rc.Width - 1, rc.Height - 1);
        }

        void DrawFloatingTag(Graphics^ g, System::Drawing::Rectangle bounds, float fx, float fy, String^ text, Color borderCol, Color textCol) {
            System::Drawing::Size sz = TextRenderer::MeasureText(g, text, mFontTag, System::Drawing::Size(bounds.Width - 16, 22),
                TextFormatFlags::SingleLine | TextFormatFlags::NoPadding | TextFormatFlags::NoPrefix);
            int tw = sz.Width + 10;
            int th = sz.Height + 4;
            int tx = scast<int>(fx);
            int ty = scast<int>(fy);
            if (tx + tw > bounds.Width - 4) tx = (std::max)(4, bounds.Width - tw - 4);
            if (tx < 4) tx = 4;
            if (ty + th > bounds.Height - 22) ty = (std::max)(4, bounds.Height - 22 - th);
            if (ty < 4) ty = 4;

            System::Drawing::Rectangle box(tx, ty, tw, th);
            SolidBrush fillBr(Color::FromArgb(228, 22, 20, 17));
            Pen bPen(borderCol, 1.0f);
            g->FillRectangle(%fillBr, box);
            g->DrawRectangle(%bPen, box.X, box.Y, box.Width - 1, box.Height - 1);
            TextRenderer::DrawText(g, text, mFontTag, box, textCol,
                TextFormatFlags::HorizontalCenter | TextFormatFlags::VerticalCenter | TextFormatFlags::SingleLine | TextFormatFlags::NoPadding | TextFormatFlags::NoPrefix);
        }

        virtual void OnMouseDown(MouseEventArgs^ e) override {
            if (e->Button == System::Windows::Forms::MouseButtons::Middle ||
                (e->Button == System::Windows::Forms::MouseButtons::Left && (Control::ModifierKeys & Keys::Shift) == Keys::Shift)) {
                mPanning = true;
                mDragging = false;
                mLastMouse = e->Location;
                mMovedDist = 0.0f;
                this->Cursor = Cursors::SizeAll;
            } else if (e->Button == System::Windows::Forms::MouseButtons::Left) {
                mDragging = true;
                mPanning = false;
                mLastMouse = e->Location;
                mMovedDist = 0.0f;
            } else if (e->Button == System::Windows::Forms::MouseButtons::Right && mSnap && mCtxMenu) {
                const int hit = HitTestNode(e->X, e->Y);
                mContextNodeArrIdx = hit;
                const bool hasHit = (hit >= 0 && scast<size_t>(hit) < mSnap->nodes.size());
                if (hasHit) {
                    const SkeletonPickerNode& hn = mSnap->nodes[hit];
                    const int bit = LayerBitForNode(hn);
                    String^ secName = LayerBitDisplayName(bit);
                    mCtxHideNode->Text = String::Format(
                        MetroEXControls::UiStrings::T(L"Hide node: {0}", L"Скрыть точку: {0}"),
                        ToNetString(hn.name));
                    mCtxHideSec->Text = String::Format(
                        MetroEXControls::UiStrings::T(L"Hide section: {0}", L"Скрыть группу: {0}"),
                        secName);
                    mCtxIsolateSec->Text = String::Format(
                        MetroEXControls::UiStrings::T(L"Show ONLY: {0}", L"Оставить только: {0}"),
                        secName);
                }
                mCtxHideNode->Visible = hasHit;
                mCtxHideSec->Visible = hasHit;
                mCtxIsolateSec->Visible = hasHit;
                const int hiddenCnt = this->GetHiddenNodeCount();
                mCtxShowAll->Text = (hiddenCnt > 0 || mVisibleLayerMask != 0xFFFFu)
                    ? String::Format(MetroEXControls::UiStrings::T(L"Show all bones & layers ({0} hidden)", L"Показать все кости и слои (скрыто: {0})"), hiddenCnt)
                    : MetroEXControls::UiStrings::T(L"Show all bones & layers", L"Показать все кости и слои");
                mCtxCenter->Text = MetroEXControls::UiStrings::T(L"Center & reset zoom", L"Центрировать и сбросить зум");
                mCtxMenu->Show(this, e->Location);
            }
            Panel::OnMouseDown(e);
        }

        virtual void OnMouseMove(MouseEventArgs^ e) override {
            if (mPanning) {
                const float dx = scast<float>(e->X - mLastMouse.X);
                const float dy = scast<float>(e->Y - mLastMouse.Y);
                mLastMouse = e->Location;
                mMovedDist += std::fabs(dx) + std::fabs(dy);
                mPanX += dx;
                mPanY += dy;
                this->Invalidate();
            } else if (mDragging) {
                const float dx = scast<float>(e->X - mLastMouse.X);
                const float dy = scast<float>(e->Y - mLastMouse.Y);
                mLastMouse = e->Location;
                mMovedDist += std::fabs(dx) + std::fabs(dy);
                if (mMovedDist > 3.0f) {
                    mYawDeg += dx * 0.65f;
                    mPitchDeg = Clamp(mPitchDeg + dy * 0.45f, -80.0f, 80.0f);
                    this->Invalidate();
                }
            } else {
                const int hit = HitTestNode(e->X, e->Y);
                if (hit != mHoverNodeArrIdx) {
                    mHoverNodeArrIdx = hit;
                    this->Cursor = (hit >= 0) ? Cursors::Hand : Cursors::Cross;
                    this->Invalidate();
                }
            }
            Panel::OnMouseMove(e);
        }

        virtual void OnMouseUp(MouseEventArgs^ e) override {
            if (mPanning && (e->Button == System::Windows::Forms::MouseButtons::Middle || e->Button == System::Windows::Forms::MouseButtons::Left)) {
                mPanning = false;
                this->Cursor = Cursors::Cross;
            }
            if (e->Button == System::Windows::Forms::MouseButtons::Left && mDragging) {
                mDragging = false;
                if (mMovedDist <= 5.0f && mSnap) {
                    const int hit = HitTestNode(e->X, e->Y);
                    if (hit >= 0 && scast<size_t>(hit) < mSnap->nodes.size()) {
                        const SkeletonPickerNode& n = mSnap->nodes[hit];
                        mSelectedKind = n.kind;
                        mSelectedIdx = n.index;
                        this->Invalidate();
                        TargetPicked(n.kind, n.index);
                    }
                }
            }
            Panel::OnMouseUp(e);
        }

        virtual void OnMouseLeave(EventArgs^ e) override {
            if (mHoverNodeArrIdx >= 0) {
                mHoverNodeArrIdx = -1;
                this->Invalidate();
            }
            Panel::OnMouseLeave(e);
        }

        virtual void OnMouseWheel(MouseEventArgs^ e) override {
            this->ZoomByDelta(e->Delta, e->Location);
            Panel::OnMouseWheel(e);
        }

    private:
        void OnCtxHideNode(Object^, EventArgs^) {
            if (mSnap && mContextNodeArrIdx >= 0 && scast<size_t>(mContextNodeArrIdx) < mSnap->nodes.size()) {
                mSnap->nodes[mContextNodeArrIdx].userHidden = true;
                mHoverNodeArrIdx = -1;
                this->Invalidate();
            }
        }

        void OnCtxHideSection(Object^, EventArgs^) {
            if (mSnap && mContextNodeArrIdx >= 0 && scast<size_t>(mContextNodeArrIdx) < mSnap->nodes.size()) {
                const int bit = LayerBitForNode(mSnap->nodes[mContextNodeArrIdx]);
                mVisibleLayerMask &= ~(1u << bit);
                mHoverNodeArrIdx = -1;
                this->Invalidate();
            }
        }

        void OnCtxIsolateSection(Object^, EventArgs^) {
            if (mSnap && mContextNodeArrIdx >= 0 && scast<size_t>(mContextNodeArrIdx) < mSnap->nodes.size()) {
                const int bit = LayerBitForNode(mSnap->nodes[mContextNodeArrIdx]);
                mVisibleLayerMask = (1u << bit);
                mHoverNodeArrIdx = -1;
                this->Invalidate();
            }
        }

        void OnCtxShowAll(Object^, EventArgs^) {
            this->ShowAllNodesAndLayers();
        }

        void OnCtxCenterView(Object^, EventArgs^) {
            this->CenterView();
        }

    private:
        SkeletonPickerSnapshot*     mSnap;
        float                       mYawDeg;
        float                       mPitchDeg;
        float                       mZoom;
        float                       mPanX;
        float                       mPanY;
        int                         mFilterKind;
        uint32_t                    mVisibleLayerMask;
        int                         mSelectedKind;
        int                         mSelectedIdx;
        int                         mHoverNodeArrIdx;
        int                         mContextNodeArrIdx;
        bool                        mDragging;
        bool                        mPanning;
        Point                       mLastMouse;
        float                       mMovedDist;
        System::Drawing::Font^      mFontTag;
        System::Drawing::Font^      mFontHint;
        System::Windows::Forms::ContextMenuStrip^ mCtxMenu;
        ToolStripMenuItem^          mCtxHideNode;
        ToolStripMenuItem^          mCtxHideSec;
        ToolStripMenuItem^          mCtxIsolateSec;
        ToolStripMenuItem^          mCtxShowAll;
        ToolStripMenuItem^          mCtxCenter;
    };

    // =========================================================================
    // Interactive 2-Column Attachment Studio Dialog
    // - Left: Filterable Target Picker (Locators/Bones/Aux/Root) + Full VFS .model Browser (all dynamic + static)
    // - Right Top: Interactive 3D-projected Skeleton Map (click directly on body to pick attach spot!)
    // - Right Bottom: Real DirectX 11 3D Asset Preview of the chosen .model
    // - Live Sync: Highlights target in main 3D viewport + optional Live Preview on Host + Add Extra stacking!
    // =========================================================================
    public ref class DlgAttachModel : public System::Windows::Forms::Form {
    public:
        DlgAttachModel(const MetroModel* hostModel,
                       String^ currentAttachedPath,
                       int currentTargetKind,
                       int currentTargetIdx,
                       bool currentSyncAnim,
                       String^ suggestedModelPath,
                       String^ defaultFilter,
                       RenderPanel^ hostRenderPanel) {
            InitDialog(hostModel, currentAttachedPath, currentTargetKind, currentTargetIdx,
                       currentSyncAnim, suggestedModelPath, defaultFilter, hostRenderPanel);
        }

        DlgAttachModel(const MetroModel* hostModel,
                       String^ currentAttachedPath,
                       int currentTargetKind,
                       int currentTargetIdx,
                       bool currentSyncAnim,
                       String^ suggestedModelPath,
                       String^ defaultFilter) {
            InitDialog(hostModel, currentAttachedPath, currentTargetKind, currentTargetIdx,
                       currentSyncAnim, suggestedModelPath, defaultFilter, nullptr);
        }

    protected:
        ~DlgAttachModel() {
            ShutdownPreviewAndRestore();
            if (mToolTip) {
                delete mToolTip;
                mToolTip = nullptr;
            }
            if (mChipFont) {
                delete mChipFont;
                mChipFont = nullptr;
            }
        }

        virtual void OnShown(EventArgs^ e) override {
            Form::OnShown(e);
            if (mPreviewPanel && !mPreviewPanel->IsDisposed && !mPreviewPanel->IsInitialized()) {
                mPreviewPanel->InitGraphics();
            }
            if (!String::IsNullOrEmpty(mCurrentPreviewPath)) {
                LoadPreviewModel(mCurrentPreviewPath);
            } else if (mLstModels && mLstModels->SelectedItem != nullptr) {
                LoadPreviewModel(mLstModels->SelectedItem->ToString());
            }
            UpdateHostTargetHighlight();
            if (mChkLivePreview && mChkLivePreview->Checked && mLstModels && mLstModels->SelectedItem != nullptr) {
                ApplyLiveHostPreview();
            }
        }

        virtual void OnFormClosed(FormClosedEventArgs^ e) override {
            ShutdownPreviewAndRestore();
            Form::OnFormClosed(e);
        }

        virtual void WndProc(Message% m) override {
            // Route mouse wheel directly to SkeletonPickerCanvas when hovering over it (even if a TextBox/ListBox has focus!)
            if (m.Msg == 0x020A && mSkeletonCanvas && !mSkeletonCanvas->IsDisposed && mSkeletonCanvas->Visible) {
                Point cursorScr = System::Windows::Forms::Cursor::Position;
                Point ptCanvas = mSkeletonCanvas->PointToClient(cursorScr);
                if (mSkeletonCanvas->ClientRectangle.Contains(ptCanvas)) {
                    const int rawW = scast<int>(m.WParam.ToInt64());
                    const short delta = scast<short>((rawW >> 16) & 0xFFFF);
                    mSkeletonCanvas->ZoomByDelta(scast<int>(delta), ptCanvas);
                    m.Result = IntPtr::Zero;
                    return;
                }
            }
            Form::WndProc(m);
        }

    public:
        property String^ SelectedModelPath { String^ get() { return mSelectedModelPath; } }
        property int SelectedTargetKind { int get() { return mSelectedTargetKind; } }
        property int SelectedTargetIndex { int get() { return mSelectedTargetIndex; } }
        property int SelectedBoneIndex { int get() { return (mSelectedTargetKind == 1) ? mSelectedTargetIndex : -1; } }
        property bool SyncAnimation { bool get() { return mSyncAnimation; } }
        property bool DetachRequested { bool get() { return mDetachRequested; } }
        property bool LivePreviewApplied { bool get() { return mCommitted && mLivePreviewApplied; } }
        property float AttachedRotXDeg { float get() { return mNumRotX ? scast<float>(System::Decimal::ToDouble(mNumRotX->Value)) : 0.0f; } }
        property float AttachedRotYDeg { float get() { return mNumRotY ? scast<float>(System::Decimal::ToDouble(mNumRotY->Value)) : 0.0f; } }
        property float AttachedRotZDeg { float get() { return mNumRotZ ? scast<float>(System::Decimal::ToDouble(mNumRotZ->Value)) : 0.0f; } }
        property float AttachedPosX    { float get() { return mNumPosX ? scast<float>(System::Decimal::ToDouble(mNumPosX->Value)) : 0.0f; } }
        property float AttachedPosY    { float get() { return mNumPosY ? scast<float>(System::Decimal::ToDouble(mNumPosY->Value)) : 0.0f; } }
        property float AttachedPosZ    { float get() { return mNumPosZ ? scast<float>(System::Decimal::ToDouble(mNumPosZ->Value)) : 0.0f; } }
        System::Windows::Forms::ContextMenuStrip^ GetLayersMenu() { return mCtxLayers; }
        uint32_t GetVisibleLayerMask() { return mSkeletonCanvas ? mSkeletonCanvas->GetVisibleLayerMask() : 0xFFFFu; }

    private:
        int Sc(int px) {
            const float sc = MetroEXControls::MetroTheme::UiScale;
            return (std::max)(1, scast<int>(std::round(px * sc)));
        }

        int MeasureChipWidth(String^ text, int minW) {
            System::Drawing::Font^ f = mChipFont ? mChipFont : MetroEXControls::MetroTheme::FontUi;
            const int tw = TextRenderer::MeasureText(
                text ? text : String::Empty,
                f,
                System::Drawing::Size(INT_MAX, Sc(24)),
                TextFormatFlags::SingleLine | TextFormatFlags::NoPrefix).Width;
            return (std::max)(Sc(minW), tw + Sc(12));
        }

        Button^ MakeFilterChip(String^ name, String^ text, int x, int y, int w, int tagVal, EventHandler^ handler) {
            Button^ b = gcnew Button();
            b->Name = name;
            b->Text = text;
            b->Tag = tagVal;
            b->Location = Point(x, y);
            b->Size = System::Drawing::Size(w, (std::max)(20, Sc(22)));
            b->FlatStyle = FlatStyle::Flat;
            b->FlatAppearance->BorderSize = 1;
            b->Padding = System::Windows::Forms::Padding(0);
            b->TextAlign = ContentAlignment::MiddleCenter;
            b->Font = mChipFont ? mChipFont : MetroEXControls::MetroTheme::FontUi;
            b->UseMnemonic = false;
            b->TabStop = false;
            b->Click += handler;
            return b;
        }

        void StyleChipButton(Button^ b, bool active) {
            if (!b) return;
            MetroEXControls::MetroTheme::EnableDarkDisabledButton(b);
            b->FlatStyle = FlatStyle::Flat;
            b->FlatAppearance->BorderSize = 1;
            if (active) {
                b->BackColor = MetroEXControls::MetroTheme::SurfaceSelected;
                b->ForeColor = MetroEXControls::MetroTheme::AccentHover;
                b->FlatAppearance->BorderColor = MetroEXControls::MetroTheme::AccentPrimary;
                b->FlatAppearance->MouseOverBackColor = Color::FromArgb(74, 51, 34);
            } else {
                b->BackColor = MetroEXControls::MetroTheme::SurfaceElevated;
                b->ForeColor = MetroEXControls::MetroTheme::TextPrimary;
                b->FlatAppearance->BorderColor = MetroEXControls::MetroTheme::BorderStrong;
                b->FlatAppearance->MouseOverBackColor = MetroEXControls::MetroTheme::SurfaceHover;
            }
        }

        void InitDialog(const MetroModel* hostModel,
                        String^ currentAttachedPath,
                        int currentTargetKind,
                        int currentTargetIdx,
                        bool currentSyncAnim,
                        String^ suggestedModelPath,
                        String^ defaultFilter,
                        RenderPanel^ hostRenderPanel) {
            mHostModel = hostModel;
            mHostRenderPanel = hostRenderPanel;
            mOrigAttachedPath = currentAttachedPath ? currentAttachedPath : String::Empty;
            mOrigTargetKind = currentTargetKind;
            mOrigTargetIndex = currentTargetIdx;
            mOrigSyncAnim = currentSyncAnim;
            mOrigRotX = hostRenderPanel ? hostRenderPanel->GetAttachedRotXDeg() : 0.0f;
            mOrigRotY = hostRenderPanel ? hostRenderPanel->GetAttachedRotYDeg() : 0.0f;
            mOrigRotZ = hostRenderPanel ? hostRenderPanel->GetAttachedRotZDeg() : 0.0f;
            mOrigPosX = hostRenderPanel ? hostRenderPanel->GetAttachedPosX() : 0.0f;
            mOrigPosY = hostRenderPanel ? hostRenderPanel->GetAttachedPosY() : 0.0f;
            mOrigPosZ = hostRenderPanel ? hostRenderPanel->GetAttachedPosZ() : 0.0f;
            mSelectedModelPath = mOrigAttachedPath;
            mSelectedTargetKind = currentTargetKind;
            mSelectedTargetIndex = currentTargetIdx;
            mSyncAnimation = currentSyncAnim;
            mSuggestedModelPath = suggestedModelPath ? suggestedModelPath : String::Empty;
            mDetachRequested = false;
            mCommitted = false;
            mLivePreviewDirty = false;
            mLivePreviewApplied = false;
            mCleanedUp = false;
            mSuppressTargetEvents = false;
            mSuppressModelEvents = false;
            mSuppressTransformEvents = false;
            mActiveTargetFilterKind = -1;
            mActiveAssetPresetIdx = 1; // Default to Dynamic models (or custom query if defaultFilter provided)
            mCurrentPreviewPath = String::Empty;

            const float uiSc = MetroEXControls::MetroTheme::UiScale;
            const float chipPt = (std::max)(6.2f, (std::min)(11.2f, 7.8f * uiSc));
            mChipFont = gcnew System::Drawing::Font(L"Segoe UI Semibold", chipPt);

            mToolTip = gcnew System::Windows::Forms::ToolTip();
            mToolTip->AutoPopDelay = 20000;
            mToolTip->InitialDelay = 300;
            mToolTip->ReshowDelay = 120;
            mToolTip->ShowAlways = true;

            const bool hasSuggestion = !String::IsNullOrEmpty(mSuggestedModelPath);
            const int pad = Sc(14);
            const int gap = Sc(4);
            const int chipH = (std::max)(20, Sc(22));
            const int rowHdrH = (std::max)(18, Sc(20));
            const int inputH = (std::max)(20, Sc(23));

            this->Text = MetroEXControls::UiStrings::T(
                L"Attach Model Studio (Interactive Skeleton / 3D Preview)",
                L"Прикрепить модель (Интерактивный скелет и 3D-предпросмотр)");
            this->FormBorderStyle = System::Windows::Forms::FormBorderStyle::FixedDialog;
            this->MaximizeBox = false;
            this->MinimizeBox = false;
            this->StartPosition = FormStartPosition::CenterParent;
            this->Name = L"DlgAttachModel";

            // Pre-collect target counts so filter chip widths are measured accurately at ANY UI scale (50%..150%)
            mTargets = gcnew List<AttachTargetOption^>();
            int locCount = 0, auxCount = 0, boneCount = 0;
            mTargets->Add(gcnew AttachTargetOption(0, -1,
                MetroEXControls::UiStrings::T(L"[ROOT] Root Origin / Co-Animated HUD Sync", L"[КОРЕНЬ] Корень / Синхронная HUD-анимация"),
                L"ROOT", String::Empty));
            if (hostModel && hostModel->IsAnimated() && hostModel->GetSkeleton()) {
                const MetroSkeleton* skel = hostModel->GetSkeleton();
                const auto& locators = skel->GetLocators();
                locCount = scast<int>(locators.size());
                for (size_t l = 0; l < locators.size(); ++l) {
                    String^ pStr = locators[l].parent.empty() ? L"root" : ToNetString(locators[l].parent);
                    String^ nm = ToNetString(locators[l].name);
                    mTargets->Add(gcnew AttachTargetOption(2, scast<int>(l),
                        String::Format(L"[LOC] {0}  ({1})", nm, pStr), nm, pStr));
                }
                const auto& auxBones = skel->GetAuxBones();
                auxCount = scast<int>(auxBones.size());
                for (size_t a = 0; a < auxBones.size(); ++a) {
                    String^ pStr = auxBones[a].parent.empty() ? L"root" : ToNetString(auxBones[a].parent);
                    String^ nm = ToNetString(auxBones[a].name);
                    mTargets->Add(gcnew AttachTargetOption(3, scast<int>(a),
                        String::Format(L"[AUX] {0}  ({1})", nm, pStr), nm, pStr));
                }
                boneCount = scast<int>(skel->GetNumBones());
                for (size_t i = 0; i < skel->GetNumBones(); ++i) {
                    String^ nm = ToNetString(skel->GetBoneName(i));
                    mTargets->Add(gcnew AttachTargetOption(1, scast<int>(i),
                        String::Format(L"[{0}] {1}", i, nm), nm, String::Empty));
                }
            }

            // Compute guaranteed non-overlapping column widths for active scale
            String^ sTgtAll  = MetroEXControls::UiStrings::T(L"All", L"Все");
            String^ sTgtLoc  = String::Format(MetroEXControls::UiStrings::T(L"Loc ({0})", L"Лок ({0})"), locCount);
            String^ sTgtBone = String::Format(MetroEXControls::UiStrings::T(L"Bones ({0})", L"Кости ({0})"), boneCount);
            String^ sTgtAux  = String::Format(L"Aux ({0})", auxCount);
            String^ sTgtRoot = MetroEXControls::UiStrings::T(L"Root", L"Корень");
            String^ sFocus   = MetroEXControls::UiStrings::T(L"Focus", L"Фокус");

            const int wTgtAll  = MeasureChipWidth(sTgtAll, 46);
            const int wTgtLoc  = MeasureChipWidth(sTgtLoc, 76);
            const int wTgtBone = MeasureChipWidth(sTgtBone, 88);
            const int wTgtAux  = MeasureChipWidth(sTgtAux, 68);
            const int wTgtRoot = MeasureChipWidth(sTgtRoot, 60);
            const int wFocus   = MeasureChipWidth(sFocus, 66);
            const int tgtRowReqW = wTgtAll + wTgtLoc + wTgtBone + wTgtAux + wTgtRoot + wFocus + gap * 5 + Sc(6);

            String^ sCatAll = MetroEXControls::UiStrings::T(L"All", L"Все");
            String^ sCatDyn = MetroEXControls::UiStrings::T(L"Dynamic", L"Динамика");
            String^ sCatAtt = MetroEXControls::UiStrings::T(L"Gear/Att", L"Обвес");
            String^ sCatWpn = MetroEXControls::UiStrings::T(L"Weapons", L"Оружие");
            String^ sCatObj = MetroEXControls::UiStrings::T(L"Objects", L"Объекты");
            String^ sCatNpc = MetroEXControls::UiStrings::T(L"NPC", L"Персонаж");

            const int wCatAll = MeasureChipWidth(sCatAll, 44);
            const int wCatDyn = MeasureChipWidth(sCatDyn, 76);
            const int wCatAtt = MeasureChipWidth(sCatAtt, 68);
            const int wCatWpn = MeasureChipWidth(sCatWpn, 72);
            const int wCatObj = MeasureChipWidth(sCatObj, 76);
            const int wCatNpc = MeasureChipWidth(sCatNpc, 80);
            const int catRowReqW = wCatAll + wCatDyn + wCatAtt + wCatWpn + wCatObj + wCatNpc + gap * 5;

            const int leftX = pad;
            const int leftW = (std::max)(Sc(474), (std::max)(tgtRowReqW, catRowReqW));

            String^ sSkelTitle = MetroEXControls::UiStrings::T(L"SKELETON MAP", L"КАРТА СКЕЛЕТА");
            String^ sFront = MetroEXControls::UiStrings::T(L"Front", L"Перед");
            String^ sSide  = MetroEXControls::UiStrings::T(L"Side", L"Бок");
            String^ sBack  = MetroEXControls::UiStrings::T(L"Back", L"Зад");
            String^ sCtr   = MetroEXControls::UiStrings::T(L"Center", L"Центр");
            String^ sLay   = MetroEXControls::UiStrings::T(L"Layers\u25BE", L"Слои\u25BE");
            const int wSkelTitle = TextRenderer::MeasureText(sSkelTitle, MetroEXControls::MetroTheme::FontSectionHdr).Width + Sc(8);
            const int wFront = MeasureChipWidth(sFront, 50);
            const int wSide  = MeasureChipWidth(sSide, 38);
            const int wBack  = MeasureChipWidth(sBack, 38);
            const int wCtr   = MeasureChipWidth(sCtr, 48);
            const int wLay   = MeasureChipWidth(MetroEXControls::UiStrings::T(L"Layers (-10)\u25BE", L"Слои (-10)\u25BE"), 62);
            const int skelHdrReqW = wSkelTitle + wFront + wSide + wBack + wCtr + wLay + gap * 5;

            const int numW = Sc(64);
            const int capW = (std::max)(Sc(66), (std::max)(
                TextRenderer::MeasureText(MetroEXControls::UiStrings::T(L"Rot (\u00B0):", L"Повор. \u00B0:"), MetroEXControls::MetroTheme::FontUi).Width,
                TextRenderer::MeasureText(MetroEXControls::UiStrings::T(L"Offset (m):", L"Сдвиг (м):"), MetroEXControls::MetroTheme::FontUi).Width) + Sc(6));
            const int wRot90  = MeasureChipWidth(L"+90\u00B0Y", 54);
            const int wRotRst = MeasureChipWidth(MetroEXControls::UiStrings::T(L"Reset", L"Сброс"), 66);
            const int wFreeHint = TextRenderer::MeasureText(
                MetroEXControls::UiStrings::T(L"3D viewport unlocked", L"3D-вьюпорт свободен"),
                MetroEXControls::MetroTheme::FontUi).Width + Sc(24);
            const int rightXformTailW = (std::max)(wRot90 + gap + wRotRst, wFreeHint);
            const int xformReqW = capW + gap + numW * 3 + gap * 2 + Sc(6) + rightXformTailW;

            const int rightX = leftX + leftW + pad;
            const int rightW = (std::max)(Sc(408), (std::max)(skelHdrReqW, xformReqW));
            const int totalW = rightX + rightW + pad;

            int y = Sc(12);

            if (hasSuggestion) {
                String^ shortName = mSuggestedModelPath;
                int slash = shortName->LastIndexOf(L'\\');
                if (slash >= 0 && slash + 1 < shortName->Length) {
                    shortName = shortName->Substring(slash + 1);
                }
                Button^ btnAuto = gcnew Button();
                btnAuto->Name = L"btnAttachAutoMatch";
                btnAuto->Text = String::Format(
                    MetroEXControls::UiStrings::T(L"Quick Auto-Match: {0}  (HUD Co-Animated Sync)", L"Быстрый автоподбор: {0}  (синхронная HUD-анимация)"),
                    shortName);
                btnAuto->Tag = L"accent";
                btnAuto->Location = Point(leftX, y);
                btnAuto->Size = System::Drawing::Size(totalW - pad * 2, Sc(28));
                btnAuto->Click += gcnew EventHandler(this, &DlgAttachModel::OnAutoMatchClicked);
                this->Controls->Add(btnAuto);
                y += Sc(36);
            }

            const int topY = y;

            // =================================================================
            // LEFT COLUMN: 1. Target Attachment Point Picker
            // =================================================================
            Label^ lblTarget = gcnew Label();
            lblTarget->Text = MetroEXControls::UiStrings::T(
                L"1. TARGET ATTACHMENT POINT (LOCATOR / BONE / AUX / ROOT)",
                L"1. ТОЧКА ПРИВЯЗКИ (ЛОКАТОР / КОСТЬ / AUX / КОРЕНЬ)");
            lblTarget->Tag = L"section";
            lblTarget->Location = Point(leftX, y);
            lblTarget->Size = System::Drawing::Size(leftW, rowHdrH);
            y += rowHdrH + Sc(2);

            // Target category filter chips (dynamically positioned left-to-right so zero overlap at any UI scale)
            EventHandler^ tgtChipClick = gcnew EventHandler(this, &DlgAttachModel::OnTargetChipClicked);
            int tx = leftX;
            mBtnTgtAll  = MakeFilterChip(L"btnTgtAll",  sTgtAll,  tx, y, wTgtAll,  -1, tgtChipClick); tx += wTgtAll + gap;
            mBtnTgtLoc  = MakeFilterChip(L"btnTgtLoc",  sTgtLoc,  tx, y, wTgtLoc,   2, tgtChipClick); tx += wTgtLoc + gap;
            mBtnTgtBone = MakeFilterChip(L"btnTgtBone", sTgtBone, tx, y, wTgtBone,  1, tgtChipClick); tx += wTgtBone + gap;
            mBtnTgtAux  = MakeFilterChip(L"btnTgtAux",  sTgtAux,  tx, y, wTgtAux,   3, tgtChipClick); tx += wTgtAux + gap;
            mBtnTgtRoot = MakeFilterChip(L"btnTgtRoot", sTgtRoot, tx, y, wTgtRoot,  0, tgtChipClick);

            mBtnFocusTarget = gcnew Button();
            mBtnFocusTarget->Name = L"btnAttachFocusTarget";
            mBtnFocusTarget->Text = sFocus;
            mBtnFocusTarget->Location = Point(leftX + leftW - wFocus, y);
            mBtnFocusTarget->Size = System::Drawing::Size(wFocus, chipH);
            mBtnFocusTarget->Font = mChipFont;
            mBtnFocusTarget->Padding = System::Windows::Forms::Padding(0);
            mBtnFocusTarget->Enabled = (mHostRenderPanel != nullptr);
            mBtnFocusTarget->Click += gcnew EventHandler(this, &DlgAttachModel::OnFocusTargetClicked);
            y += chipH + Sc(4);

            mTxtTargetFilter = gcnew TextBox();
            mTxtTargetFilter->Name = L"txtAttachTargetFilter";
            mTxtTargetFilter->Location = Point(leftX, y);
            mTxtTargetFilter->Size = System::Drawing::Size(leftW, inputH);
            mTxtTargetFilter->TextChanged += gcnew EventHandler(this, &DlgAttachModel::OnTargetFilterChanged);
            y += inputH + Sc(4);

            const int lstTargetH = Sc(132);
            mLstTargets = gcnew ListBox();
            mLstTargets->Name = L"lstAttachTargets";
            mLstTargets->Location = Point(leftX, y);
            mLstTargets->Size = System::Drawing::Size(leftW, lstTargetH);
            mLstTargets->IntegralHeight = false;
            mLstTargets->HorizontalScrollbar = true;
            mLstTargets->SelectedIndexChanged += gcnew EventHandler(this, &DlgAttachModel::OnTargetSelectionChanged);
            y += lstTargetH + Sc(10);

            // =================================================================
            // LEFT COLUMN: 2. Select .model Asset Browser (ALL Dynamic & Static!)
            // =================================================================
            const int countLblW = Sc(132);
            Label^ lblSearch = gcnew Label();
            lblSearch->Text = MetroEXControls::UiStrings::T(L"2. SELECT .MODEL ASSET (ANY DYNAMIC OR STATIC)", L"2. ВЫБЕРИТЕ .MODEL (ЛЮБАЯ ДИНАМИКА ИЛИ СТАТИКА)");
            lblSearch->Tag = L"section";
            lblSearch->AutoEllipsis = true;
            lblSearch->Location = Point(leftX, y);
            lblSearch->Size = System::Drawing::Size(leftW - countLblW, rowHdrH);

            mLblModelCount = gcnew Label();
            mLblModelCount->Name = L"lblAttachModelCount";
            mLblModelCount->Tag = L"muted";
            mLblModelCount->TextAlign = ContentAlignment::MiddleRight;
            mLblModelCount->Location = Point(leftX + leftW - countLblW, y);
            mLblModelCount->Size = System::Drawing::Size(countLblW, rowHdrH);
            y += rowHdrH + Sc(2);

            EventHandler^ assetChipClick = gcnew EventHandler(this, &DlgAttachModel::OnAssetChipClicked);
            int cx = leftX;
            mBtnCatAll = MakeFilterChip(L"btnCatAll", sCatAll, cx, y, wCatAll, 0, assetChipClick); cx += wCatAll + gap;
            mBtnCatDyn = MakeFilterChip(L"btnCatDyn", sCatDyn, cx, y, wCatDyn, 1, assetChipClick); cx += wCatDyn + gap;
            mBtnCatAtt = MakeFilterChip(L"btnCatAtt", sCatAtt, cx, y, wCatAtt, 2, assetChipClick); cx += wCatAtt + gap;
            mBtnCatWpn = MakeFilterChip(L"btnCatWpn", sCatWpn, cx, y, wCatWpn, 3, assetChipClick); cx += wCatWpn + gap;
            mBtnCatObj = MakeFilterChip(L"btnCatObj", sCatObj, cx, y, wCatObj, 4, assetChipClick); cx += wCatObj + gap;
            mBtnCatNpc = MakeFilterChip(L"btnCatNpc", sCatNpc, cx, y, (std::max)(wCatNpc, leftX + leftW - cx), 5, assetChipClick);
            y += chipH + Sc(4);

            const int searchBtnW = (std::max)(Sc(80), MeasureChipWidth(MetroEXControls::UiStrings::T(L"Search", L"Поиск"), 72));
            mTxtFilter = gcnew TextBox();
            mTxtFilter->Name = L"txtAttachFilter";
            mTxtFilter->Location = Point(leftX, y);
            mTxtFilter->Size = System::Drawing::Size(leftW - searchBtnW - Sc(6), inputH);
            mTxtFilter->Text = !String::IsNullOrEmpty(defaultFilter) ? defaultFilter : L"meshes\\dynamic\\";
            mTxtFilter->TextChanged += gcnew EventHandler(this, &DlgAttachModel::OnFilterChanged);

            Button^ btnSearch = gcnew Button();
            btnSearch->Name = L"btnAttachSearch";
            btnSearch->Text = MetroEXControls::UiStrings::T(L"Search", L"Поиск");
            btnSearch->Location = Point(leftX + leftW - searchBtnW, y - 1);
            btnSearch->Size = System::Drawing::Size(searchBtnW, inputH + 2);
            btnSearch->Click += gcnew EventHandler(this, &DlgAttachModel::OnSearchClicked);
            y += inputH + Sc(6);

            const int lstModelsH = Sc(236);
            mLstModels = gcnew ListBox();
            mLstModels->Name = L"lstAttachModels";
            mLstModels->Location = Point(leftX, y);
            mLstModels->Size = System::Drawing::Size(leftW, lstModelsH);
            mLstModels->IntegralHeight = false;
            mLstModels->HorizontalScrollbar = true;
            mLstModels->SelectedIndexChanged += gcnew EventHandler(this, &DlgAttachModel::OnModelSelectionChanged);
            mLstModels->DoubleClick += gcnew EventHandler(this, &DlgAttachModel::OnAttachClicked);
            y += lstModelsH + Sc(8);

            const int chkStepH = (std::max)(22, Sc(24));
            mChkSyncAnim = gcnew CheckBox();
            mChkSyncAnim->Name = L"chkAttachSyncAnim";
            mChkSyncAnim->Text = MetroEXControls::UiStrings::T(
                L"Sync animation with host model (for HUD hands + weapon)",
                L"Синхронизировать анимацию с основной моделью (для HUD-связки)");
            mChkSyncAnim->Checked = (currentTargetKind == 0) ? currentSyncAnim : false;
            mChkSyncAnim->AutoSize = true;
            mChkSyncAnim->Location = Point(leftX + 2, y);
            mChkSyncAnim->CheckedChanged += gcnew EventHandler(this, &DlgAttachModel::OnPreviewOptionChanged);
            y += chkStepH;

            mChkLivePreview = gcnew CheckBox();
            mChkLivePreview->Name = L"chkAttachLivePreview";
            mChkLivePreview->Text = MetroEXControls::UiStrings::T(
                L"Live preview on main 3D viewport (auto-reverts on Cancel)",
                L"Живой предпросмотр на главной 3D-модели (откатится при Отмене)");
            mChkLivePreview->Checked = (mHostRenderPanel != nullptr);
            mChkLivePreview->Enabled = (mHostRenderPanel != nullptr);
            mChkLivePreview->AutoSize = true;
            mChkLivePreview->Location = Point(leftX + 2, y);
            mChkLivePreview->CheckedChanged += gcnew EventHandler(this, &DlgAttachModel::OnLivePreviewToggled);
            const int leftBottom = y + chkStepH;

            // =================================================================
            // RIGHT COLUMN: Top = Interactive Skeleton Map, Bottom = 3D Preview
            // =================================================================
            int ry = topY;

            Label^ lblSkelMap = gcnew Label();
            lblSkelMap->Text = sSkelTitle;
            lblSkelMap->Tag = L"section";
            lblSkelMap->Location = Point(rightX, ry + Sc(2));
            lblSkelMap->Size = System::Drawing::Size(wSkelTitle, rowHdrH);

            int sx = rightX + rightW;
            sx -= wLay;   mBtnSkelLayers = MakeFilterChip(L"btnSkelLayers", sLay,   sx, ry, wLay,   4, gcnew EventHandler(this, &DlgAttachModel::OnSkelLayersClicked));
            sx -= gap + wCtr;   Button^ btnViewCtr   = MakeFilterChip(L"btnSkelCenter", sCtr,   sx, ry, wCtr,   3, gcnew EventHandler(this, &DlgAttachModel::OnSkelCenterClicked));
            sx -= gap + wBack;  Button^ btnViewBack  = MakeFilterChip(L"btnSkelBack",   sBack,  sx, ry, wBack,  2, gcnew EventHandler(this, &DlgAttachModel::OnSkelViewBack));
            sx -= gap + wSide;  Button^ btnViewSide  = MakeFilterChip(L"btnSkelSide",   sSide,  sx, ry, wSide,  1, gcnew EventHandler(this, &DlgAttachModel::OnSkelViewSide));
            sx -= gap + wFront; Button^ btnViewFront = MakeFilterChip(L"btnSkelFront",  sFront, sx, ry, wFront, 0, gcnew EventHandler(this, &DlgAttachModel::OnSkelViewFront));
            ry += chipH + Sc(4);

            mCtxLayers = gcnew System::Windows::Forms::ContextMenuStrip();
            mCtxLayers->Name = L"ctxAttachSkelLayers";
            mCtxLayers->Tag = L"visibility_layers";
            mCtxLayers->Closing += gcnew ToolStripDropDownClosingEventHandler(this, &DlgAttachModel::OnLayersMenuClosing);
            mLayerItems = gcnew cli::array<ToolStripMenuItem^>(10);
            for (int b = 0; b < 10; ++b) {
                ToolStripMenuItem^ mi = gcnew ToolStripMenuItem(SkeletonPickerCanvas::LayerBitDisplayName(b));
                mi->Name = String::Format(L"miLayer_{0}", b);
                mi->CheckOnClick = false;
                mi->Checked = true;
                mi->Tag = b;
                mi->Click += gcnew EventHandler(this, &DlgAttachModel::OnLayerBitItemClicked);
                mLayerItems[b] = mi;
                mCtxLayers->Items->Add(mi);
            }
            mCtxLayers->Items->Add(gcnew ToolStripSeparator());
            ToolStripMenuItem^ miHideFace = gcnew ToolStripMenuItem(MetroEXControls::UiStrings::T(L"Quick: Hide Face bones (42)", L"Быстро: скрыть лицо (42 кости)"));
            miHideFace->Name = L"miLayerQuickHideFace";
            miHideFace->Click += gcnew EventHandler(this, &DlgAttachModel::OnQuickHideFaceClicked);
            ToolStripMenuItem^ miHideSel = gcnew ToolStripMenuItem(MetroEXControls::UiStrings::T(L"Hide currently selected node", L"Скрыть выбранную точку"));
            miHideSel->Name = L"miLayerHideSelected";
            miHideSel->Click += gcnew EventHandler(this, &DlgAttachModel::OnHideSelectedNodeClicked);
            ToolStripMenuItem^ miShowAll = gcnew ToolStripMenuItem(MetroEXControls::UiStrings::T(L"Show all bones & layers", L"Показать все кости и слои"));
            miShowAll->Name = L"miLayerShowAll";
            miShowAll->Click += gcnew EventHandler(this, &DlgAttachModel::OnShowAllLayersClicked);
            mCtxLayers->Items->Add(miHideFace);
            mCtxLayers->Items->Add(miHideSel);
            mCtxLayers->Items->Add(miShowAll);
            MetroEXControls::MetroTheme::StyleContextMenu(mCtxLayers);
            // Critical: enable left check margin so visible [✓] (green) and hidden [×] (red) icons render clearly on the left!
            mCtxLayers->ShowImageMargin = false;
            mCtxLayers->ShowCheckMargin = true;

            const EvaluatedPose* livePose = mHostRenderPanel ? mHostRenderPanel->GetCurrentEvaluatedPose() : nullptr;
            const int skelCanvasH = Sc(236);
            mSkeletonCanvas = gcnew SkeletonPickerCanvas(hostModel, livePose);
            mSkeletonCanvas->Name = L"skeletonPickerCanvas";
            mSkeletonCanvas->Location = Point(rightX, ry);
            mSkeletonCanvas->Size = System::Drawing::Size(rightW, skelCanvasH);
            mSkeletonCanvas->SetSelectedTarget(mSelectedTargetKind, mSelectedTargetIndex);
            mSkeletonCanvas->TargetPicked += gcnew System::Action<int, int>(this, &DlgAttachModel::OnSkeletonCanvasTargetPicked);
            ry += skelCanvasH + Sc(10);

            const int prevHdrW = Sc(140);
            Label^ lblPrevHdr = gcnew Label();
            lblPrevHdr->Text = MetroEXControls::UiStrings::T(L"3D PREVIEW", L"3D-ПРЕДПРОСМОТР");
            lblPrevHdr->Tag = L"section";
            lblPrevHdr->Location = Point(rightX, ry);
            lblPrevHdr->Size = System::Drawing::Size(prevHdrW, rowHdrH);

            mLblPreviewStats = gcnew Label();
            mLblPreviewStats->Name = L"lblAttachPreviewStats";
            mLblPreviewStats->Tag = L"muted";
            mLblPreviewStats->TextAlign = ContentAlignment::MiddleRight;
            mLblPreviewStats->AutoEllipsis = true;
            mLblPreviewStats->UseMnemonic = false;
            mLblPreviewStats->Location = Point(rightX + prevHdrW, ry);
            mLblPreviewStats->Size = System::Drawing::Size(rightW - prevHdrW, rowHdrH);
            mLblPreviewStats->Text = MetroEXControls::UiStrings::T(L"Select a .model to preview", L"Выберите .model для просмотра");
            ry += rowHdrH + Sc(2);

            const int previewH = Sc(216);
            Panel^ previewBorder = gcnew Panel();
            previewBorder->Name = L"pnlAttachPreviewBorder";
            previewBorder->Location = Point(rightX, ry);
            previewBorder->Size = System::Drawing::Size(rightW, previewH);
            previewBorder->Padding = System::Windows::Forms::Padding(1);
            previewBorder->BackColor = MetroEXControls::MetroTheme::BorderStrong;

            mPreviewPanel = gcnew RenderPanel();
            mPreviewPanel->Name = L"mAttachPreviewRenderPanel";
            mPreviewPanel->Dock = DockStyle::Fill;
            previewBorder->Controls->Add(mPreviewPanel);
            ry += previewH + Sc(8);

            // Attachment Local Transform Strip: Rotation (Pitch/Yaw/Roll deg) + Position Offset (m)
            const int numX0 = rightX + capW + gap;
            const int numX1 = numX0 + numW + gap;
            const int numX2 = numX1 + numW + gap;
            const int btnX0 = numX2 + numW + Sc(6);
            const int rowStepY = (std::max)(26, Sc(28));

            Label^ lblRotCap = gcnew Label();
            lblRotCap->Text = MetroEXControls::UiStrings::T(L"Rot (\u00B0):", L"Повор. \u00B0:");
            lblRotCap->Tag = L"muted";
            lblRotCap->Location = Point(rightX, ry + Sc(3));
            lblRotCap->Size = System::Drawing::Size(capW, rowHdrH);

            mNumRotX = MakeTransformNum(L"numAttachRotX", numX0, ry, numW, -180, 180, 5, 0, mOrigRotX);
            mNumRotY = MakeTransformNum(L"numAttachRotY", numX1, ry, numW, -180, 180, 5, 0, mOrigRotY);
            mNumRotZ = MakeTransformNum(L"numAttachRotZ", numX2, ry, numW, -180, 180, 5, 0, mOrigRotZ);

            Button^ btnRotY90 = MakeFilterChip(L"btnAttachRotY90", L"+90\u00B0Y", btnX0, ry, wRot90, 0, gcnew EventHandler(this, &DlgAttachModel::OnRotateY90Clicked));
            Button^ btnRotReset = MakeFilterChip(L"btnAttachTransformReset", MetroEXControls::UiStrings::T(L"Reset", L"Сброс"), btnX0 + wRot90 + gap, ry, (std::max)(wRotRst, rightX + rightW - (btnX0 + wRot90 + gap)), 1, gcnew EventHandler(this, &DlgAttachModel::OnResetTransformClicked));
            ry += rowStepY;

            Label^ lblPosCap = gcnew Label();
            lblPosCap->Text = MetroEXControls::UiStrings::T(L"Offset (m):", L"Сдвиг (м):");
            lblPosCap->Tag = L"muted";
            lblPosCap->Location = Point(rightX, ry + Sc(3));
            lblPosCap->Size = System::Drawing::Size(capW, rowHdrH);

            mNumPosX = MakeTransformNum(L"numAttachPosX", numX0, ry, numW, -2.0, 2.0, 0.02, 2, mOrigPosX);
            mNumPosY = MakeTransformNum(L"numAttachPosY", numX1, ry, numW, -2.0, 2.0, 0.02, 2, mOrigPosY);
            mNumPosZ = MakeTransformNum(L"numAttachPosZ", numX2, ry, numW, -2.0, 2.0, 0.02, 2, mOrigPosZ);

            Label^ lblFreeVpHint = gcnew Label();
            lblFreeVpHint->Text = MetroEXControls::UiStrings::T(L"3D viewport unlocked", L"3D-вьюпорт свободен");
            lblFreeVpHint->Tag = L"muted";
            lblFreeVpHint->AutoEllipsis = true;
            lblFreeVpHint->TextAlign = ContentAlignment::MiddleRight;
            lblFreeVpHint->Location = Point(btnX0, ry + Sc(3));
            lblFreeVpHint->Size = System::Drawing::Size((std::max)(Sc(80), rightX + rightW - btnX0), rowHdrH);
            const int rightBottom = ry + rowStepY;

            // =================================================================
            // BOTTOM ACTION BAR
            // =================================================================
            const int btnH = (std::max)(26, Sc(30));
            const int btnY = (std::max)(leftBottom, rightBottom) + Sc(10);
            const int btnGap = Sc(8);

            const int wDetach = (std::max)(Sc(112), TextRenderer::MeasureText(MetroEXControls::UiStrings::T(L"Detach All", L"Открепить"), MetroEXControls::MetroTheme::FontUi).Width + Sc(26));
            const int wCancel = (std::max)(Sc(100), TextRenderer::MeasureText(MetroEXControls::UiStrings::T(L"Cancel", L"Отмена"), MetroEXControls::MetroTheme::FontUi).Width + Sc(26));
            const int wAttach = (std::max)(Sc(112), TextRenderer::MeasureText(MetroEXControls::UiStrings::T(L"Attach", L"Прикрепить"), MetroEXControls::MetroTheme::FontUi).Width + Sc(26));
            const int wAddExt = (std::max)(Sc(134), TextRenderer::MeasureText(MetroEXControls::UiStrings::T(L"+ Add to Bone", L"+ Добавить ещё"), MetroEXControls::MetroTheme::FontUi).Width + Sc(26));

            mBtnDetach = gcnew Button();
            mBtnDetach->Name = L"btnAttachDetach";
            mBtnDetach->Text = MetroEXControls::UiStrings::T(L"Detach All", L"Открепить");
            mBtnDetach->Location = Point(leftX, btnY);
            mBtnDetach->Size = System::Drawing::Size(wDetach, btnH);
            const bool hasAnyExisting = !String::IsNullOrEmpty(mOrigAttachedPath) ||
                                        (mHostRenderPanel != nullptr && mHostRenderPanel->GetSubAttachmentCount() > 0);
            mBtnDetach->Enabled = hasAnyExisting;
            mBtnDetach->Click += gcnew EventHandler(this, &DlgAttachModel::OnDetachClicked);

            const int cancelX = totalW - pad - wCancel;
            const int attachX = cancelX - btnGap - wAttach;
            const int addExtX = attachX - btnGap - wAddExt;

            mBtnAddExtra = gcnew Button();
            mBtnAddExtra->Name = L"btnAttachAddExtra";
            mBtnAddExtra->Text = MetroEXControls::UiStrings::T(L"+ Add to Bone", L"+ Добавить ещё");
            mBtnAddExtra->Location = Point(addExtX, btnY);
            mBtnAddExtra->Size = System::Drawing::Size(wAddExt, btnH);
            mBtnAddExtra->Enabled = (mHostRenderPanel != nullptr);
            mBtnAddExtra->Click += gcnew EventHandler(this, &DlgAttachModel::OnAddExtraClicked);

            Button^ btnAttach = gcnew Button();
            btnAttach->Name = L"btnAttachConfirm";
            btnAttach->Text = MetroEXControls::UiStrings::T(L"Attach", L"Прикрепить");
            btnAttach->Tag = L"accent";
            btnAttach->Location = Point(attachX, btnY);
            btnAttach->Size = System::Drawing::Size(wAttach, btnH);
            btnAttach->Click += gcnew EventHandler(this, &DlgAttachModel::OnAttachClicked);

            Button^ btnCancel = gcnew Button();
            btnCancel->Name = L"btnAttachCancel";
            btnCancel->Text = MetroEXControls::UiStrings::T(L"Cancel", L"Отмена");
            btnCancel->Location = Point(cancelX, btnY);
            btnCancel->Size = System::Drawing::Size(wCancel, btnH);
            btnCancel->Click += gcnew EventHandler(this, &DlgAttachModel::OnCancelClicked);

            const int totalH = btnY + btnH + pad;
            this->ClientSize = System::Drawing::Size(totalW, totalH);

            // Rich explanatory tooltips (RU/EN) for every point type, filter chip, skeleton map control, and transform action
            auto T = gcnew System::Func<String^, String^, String^>(&MetroEXControls::UiStrings::T);
            mToolTip->SetToolTip(mBtnTgtAll, T(
                L"All attachment targets combined: locators, skeleton bones, Aux helper bones, and model root.\nUse the category chips to narrow down the list.",
                L"Показать все точки привязки сразу: локаторы, кости скелета, вспомогательные Aux-кости и корень модели.\nНажмите на фильтр справа, чтобы оставить только нужный тип."));
            mToolTip->SetToolTip(mBtnTgtLoc, T(
                L"Locators (Loc) — official 4A Engine named equipment & weapon sockets (e.g. loc_optika, loc_attach_head, loc_lazer).\nThe game mounts optics, silencers, helmets, pouches, and gear to locators. Shown as pink diamonds on the skeleton map.",
                L"Локаторы (Лок) — штатные именные точки крепления 4A Engine (например, loc_optika, loc_attach_head, loc_lazer).\nИменно на них игра ставит прицелы, глушители, шлемы, броню и подсумки. На карте скелета отмечены розовыми ромбами."));
            mToolTip->SetToolTip(mBtnTgtBone, T(
                L"Skeleton Bones (e.g. bip01_head, bip01_r_hand) — primary animated rig joints.\nChoose a bone when no dedicated locator exists or to attach an item directly to an animated body part.",
                L"Кости скелета (например, bip01_head, bip01_r_hand) — основные анимированные суставы рига.\nВыбирайте кость, если для нужного места нет готового локатора или нужно привязать объект напрямую к части тела."));
            mToolTip->SetToolTip(mBtnTgtAux, T(
                L"Aux Bones (Auxiliary) — secondary helper/procedural bones used by 4A Engine for cloth, straps, dangling gear, and constraints.\nShown as squares on the skeleton map.",
                L"Aux-кости (Auxiliary) — вспомогательные и процедурные кости 4A Engine (инерция снаряжения, ремни, ткань, ограничители).\nНа карте скелета отображаются квадратами."));
            mToolTip->SetToolTip(mBtnTgtRoot, T(
                L"Root Origin (0, 0, 0) — model space origin without parenting to a moving bone.\nUse for co-animated HUD pairs (first-person hands + weapon sharing a synchronized animation).",
                L"Корень модели (0, 0, 0) — привязка к началу координат модели без наследования движения отдельной кости.\nНужен для синхронных HUD-связок (руки от 1-го лица + оружие с общей анимацией)."));
            mToolTip->SetToolTip(mBtnFocusTarget, T(
                L"Frame & zoom the main 3D viewport camera directly onto the selected locator / bone / Aux point for easy alignment.",
                L"Навести камеру главного 3D-вьюпорта прямо на выбранную точку (локатор / кость / Aux), чтобы удобно подгонять поворот и сдвиг."));
            mToolTip->SetToolTip(mTxtTargetFilter, T(
                L"Instant search across locator, bone, and Aux names (e.g. head, hand, optika, spine).",
                L"Быстрый фильтр по имени локатора, кости или Aux (например: head, hand, optika, spine)."));
            mToolTip->SetToolTip(mBtnCatAll, T(L"Search across all .model files in the archive (dynamic + static).", L"Показать все .model файлы архива (динамика и статика)."));
            mToolTip->SetToolTip(mBtnCatDyn, T(L"Dynamic animated models (meshes\\dynamic\\): characters, HUD hands, weapons, attachments, mutants.", L"Динамические модели (meshes\\dynamic\\): персонажи, HUD-руки, оружие, обвесы, мутанты."));
            mToolTip->SetToolTip(mBtnCatAtt, T(L"Weapon & character gear/attachments (meshes\\dynamic\\hud\\weapon\\att\\ and equipment).", L"Обвесы и снаряжение: прицелы, глушители, магазины, шлемы и экипировка."));
            mToolTip->SetToolTip(mBtnCatWpn, T(L"Weapons (meshes\\dynamic\\hud\\weapon\\ and world weapons).", L"Оружие: HUD-стволы и мировые модели оружия."));
            mToolTip->SetToolTip(mBtnCatObj, T(L"Props & static/dynamic objects (meshes\\objects\\).", L"Объекты и пропсы окружения (meshes\\objects\\)."));
            mToolTip->SetToolTip(mBtnCatNpc, T(L"Human characters, helmets, armor & NPCs (meshes\\dynamic\\human\\).", L"Персонажи-люди, NPC и комплекты экипировки (meshes\\dynamic\\human\\)."));
            mToolTip->SetToolTip(mTxtFilter, T(L"Filter .model paths by substring or folder name.", L"Поиск .model по части имени файла или папки."));
            mToolTip->SetToolTip(btnSearch, T(L"Run search with current query.", L"Выполнить поиск по введённому запросу."));
            mToolTip->SetToolTip(mChkSyncAnim, T(
                L"ON: Synchronizes playback of matching animations between the host model and attached model (e.g. HUD hands + weapon reload).\nOFF: Attached model stays in bind/static pose on the chosen socket.",
                L"ВКЛ: синхронизирует проигрывание совпадающих анимаций основной и прикреплённой моделей (например, перезарядка HUD-рук и оружия).\nВЫКЛ: модель просто следует за выбранной точкой в базовой позе."));
            mToolTip->SetToolTip(mChkLivePreview, T(
                L"ON: Immediately previews the selected attachment on the main 3D viewport (automatically reverted if you press Cancel).\nOFF: Preview only inside the small preview window.",
                L"ВКЛ: сразу показывает примерку модели на главном 3D-вьюпорте (при нажатии «Отмена» всё откатится назад).\nВЫКЛ: предпросмотр только в малом окне справа."));
            mToolTip->SetToolTip(btnViewFront, T(L"Snap skeleton map camera to Front view.", L"Повернуть карту скелета: вид спереди."));
            mToolTip->SetToolTip(btnViewSide,  T(L"Snap skeleton map camera to Side profile view.", L"Повернуть карту скелета: вид сбоку."));
            mToolTip->SetToolTip(btnViewBack,  T(L"Snap skeleton map camera to Back view.", L"Повернуть карту скелета: вид сзади."));
            mToolTip->SetToolTip(btnViewCtr,   T(L"Reset zoom & center the skeleton map.", L"Отцентрировать и сбросить масштаб карты скелета."));
            mToolTip->SetToolTip(mBtnSkelLayers, T(
                L"Toggle visibility of bone groups, locators, and Aux bones on the skeleton map.\nGreen [✓] = visible, Red [×] = hidden.",
                L"Показать или скрыть отдельные слои костей, локаторы и Aux на карте скелета.\nЗелёный [✓] — слой виден, красный [×] — слой скрыт."));
            mToolTip->SetToolTip(btnRotY90, T(L"Quickly rotate attached model +90° around the vertical Y axis.", L"Быстро повернуть прикрепляемую модель на +90° вокруг вертикальной оси Y."));
            mToolTip->SetToolTip(btnRotReset, T(L"Reset local rotation (0°,0°,0°) and position offset (0,0,0 m).", L"Сбросить локальный поворот (0°, 0°, 0°) и сдвиг (0, 0, 0 м) в ноль."));
            mToolTip->SetToolTip(mBtnAddExtra, T(
                L"Stack this model as an extra sub-attachment without replacing previously attached items (e.g. helmet + backpack + goggles).",
                L"Добавить эту модель дополнительным слоем, не заменяя уже прикреплённые (например: шлем + противогаз + рюкзак)."));

            this->Controls->Add(lblTarget);
            this->Controls->Add(mBtnTgtAll);
            this->Controls->Add(mBtnTgtLoc);
            this->Controls->Add(mBtnTgtBone);
            this->Controls->Add(mBtnTgtAux);
            this->Controls->Add(mBtnTgtRoot);
            this->Controls->Add(mBtnFocusTarget);
            this->Controls->Add(mTxtTargetFilter);
            this->Controls->Add(mLstTargets);
            this->Controls->Add(lblSearch);
            this->Controls->Add(mLblModelCount);
            this->Controls->Add(mBtnCatAll);
            this->Controls->Add(mBtnCatDyn);
            this->Controls->Add(mBtnCatAtt);
            this->Controls->Add(mBtnCatWpn);
            this->Controls->Add(mBtnCatObj);
            this->Controls->Add(mBtnCatNpc);
            this->Controls->Add(mTxtFilter);
            this->Controls->Add(btnSearch);
            this->Controls->Add(mLstModels);
            this->Controls->Add(mChkSyncAnim);
            this->Controls->Add(mChkLivePreview);
            this->Controls->Add(lblSkelMap);
            this->Controls->Add(btnViewFront);
            this->Controls->Add(btnViewSide);
            this->Controls->Add(btnViewBack);
            this->Controls->Add(btnViewCtr);
            this->Controls->Add(mBtnSkelLayers);
            this->Controls->Add(mSkeletonCanvas);
            this->Controls->Add(lblPrevHdr);
            this->Controls->Add(mLblPreviewStats);
            this->Controls->Add(previewBorder);
            this->Controls->Add(lblRotCap);
            this->Controls->Add(mNumRotX);
            this->Controls->Add(mNumRotY);
            this->Controls->Add(mNumRotZ);
            this->Controls->Add(btnRotY90);
            this->Controls->Add(btnRotReset);
            this->Controls->Add(lblPosCap);
            this->Controls->Add(mNumPosX);
            this->Controls->Add(mNumPosY);
            this->Controls->Add(mNumPosZ);
            this->Controls->Add(lblFreeVpHint);
            this->Controls->Add(mBtnDetach);
            this->Controls->Add(mBtnAddExtra);
            this->Controls->Add(btnAttach);
            this->Controls->Add(btnCancel);

            MetroEXControls::MetroTheme::Apply(this);
            // Re-apply chip fonts after MetroTheme::Apply so compact filter chips stay perfectly sized at 50%..150%
            cli::array<Button^>^ chipBtns = gcnew cli::array<Button^>{
                mBtnTgtAll, mBtnTgtLoc, mBtnTgtBone, mBtnTgtAux, mBtnTgtRoot, mBtnFocusTarget,
                mBtnCatAll, mBtnCatDyn, mBtnCatAtt, mBtnCatWpn, mBtnCatObj, mBtnCatNpc,
                btnViewFront, btnViewSide, btnViewBack, btnViewCtr, mBtnSkelLayers, btnRotY90, btnRotReset
            };
            for each (Button^ cb in chipBtns) {
                if (cb && mChipFont) cb->Font = mChipFont;
            }
            previewBorder->BackColor = MetroEXControls::MetroTheme::BorderStrong;
            cli::array<NumericUpDown^>^ allNums = gcnew cli::array<NumericUpDown^>{ mNumRotX, mNumRotY, mNumRotZ, mNumPosX, mNumPosY, mNumPosZ };
            for each (NumericUpDown^ n in allNums) {
                if (!n) continue;
                n->BackColor = MetroEXControls::MetroTheme::SurfaceInput;
                n->ForeColor = MetroEXControls::MetroTheme::TextPrimary;
                n->BorderStyle = BorderStyle::FixedSingle;
                for each (Control^ ch in n->Controls) {
                    if (dynamic_cast<TextBoxBase^>(ch) != nullptr) {
                        ch->BackColor = MetroEXControls::MetroTheme::SurfaceInput;
                        ch->ForeColor = MetroEXControls::MetroTheme::TextPrimary;
                    }
                }
            }
            mLstTargets->Font = MetroEXControls::MetroTheme::FontMono;
            mLstModels->Font = MetroEXControls::MetroTheme::FontMono;
            mLblModelCount->Font = MetroEXControls::MetroTheme::FontMono;
            mLblPreviewStats->Font = MetroEXControls::MetroTheme::FontMono;
            StyleChipButton(btnViewFront, false);
            StyleChipButton(btnViewSide, false);
            StyleChipButton(btnViewBack, false);
            StyleChipButton(btnViewCtr, false);
            StyleChipButton(mBtnSkelLayers, false);
            StyleChipButton(btnRotY90, false);
            StyleChipButton(btnRotReset, false);
            lblFreeVpHint->ForeColor = MetroEXControls::MetroTheme::StatusOk;
            UpdateTargetChipStyles();
            UpdateAssetChipStyles();

            // Set cue banners on search boxes
            mTxtTargetFilter->HandleCreated += gcnew EventHandler(this, &DlgAttachModel::OnTargetFilterHandleCreated);
            mTxtFilter->HandleCreated += gcnew EventHandler(this, &DlgAttachModel::OnModelFilterHandleCreated);

            RebuildFilteredTargets();
            PopulateModels(mTxtFilter->Text);
        }

        void OnTargetFilterHandleCreated(Object^, EventArgs^) {
            if (mTxtTargetFilter && mTxtTargetFilter->IsHandleCreated) {
                String^ cue = MetroEXControls::UiStrings::T(
                    L"Filter locators / bones (e.g. hand, head, back, spine)...",
                    L"Фильтр костей/локаторов (hand, head, back, spine)...");
                pin_ptr<const wchar_t> wcue = PtrToStringChars(cue);
                ::SendMessageW(scast<HWND>(mTxtTargetFilter->Handle.ToPointer()), 0x1501u, 1, rcast<LPARAM>(wcue));
            }
        }

        void OnModelFilterHandleCreated(Object^, EventArgs^) {
            if (mTxtFilter && mTxtFilter->IsHandleCreated) {
                String^ cue = MetroEXControls::UiStrings::T(
                    L"Search any .model (dynamic, objects, wpn, human)...",
                    L"Поиск любой .model (dynamic, objects, wpn, human)...");
                pin_ptr<const wchar_t> wcue = PtrToStringChars(cue);
                ::SendMessageW(scast<HWND>(mTxtFilter->Handle.ToPointer()), 0x1501u, 1, rcast<LPARAM>(wcue));
            }
        }

        void UpdateTargetChipStyles() {
            StyleChipButton(mBtnTgtAll,  mActiveTargetFilterKind == -1);
            StyleChipButton(mBtnTgtLoc,  mActiveTargetFilterKind == 2);
            StyleChipButton(mBtnTgtBone, mActiveTargetFilterKind == 1);
            StyleChipButton(mBtnTgtAux,  mActiveTargetFilterKind == 3);
            StyleChipButton(mBtnTgtRoot, mActiveTargetFilterKind == 0);
        }

        void UpdateAssetChipStyles() {
            StyleChipButton(mBtnCatAll, mActiveAssetPresetIdx == 0);
            StyleChipButton(mBtnCatDyn, mActiveAssetPresetIdx == 1);
            StyleChipButton(mBtnCatAtt, mActiveAssetPresetIdx == 2);
            StyleChipButton(mBtnCatWpn, mActiveAssetPresetIdx == 3);
            StyleChipButton(mBtnCatObj, mActiveAssetPresetIdx == 4);
            StyleChipButton(mBtnCatNpc, mActiveAssetPresetIdx == 5);
        }

        void RebuildFilteredTargets() {
            if (!mLstTargets || !mTargets) return;
            String^ q = mTxtTargetFilter ? mTxtTargetFilter->Text->Trim() : String::Empty;
            mSuppressTargetEvents = true;
            mLstTargets->BeginUpdate();
            mLstTargets->Items->Clear();
            int selRow = -1;
            for (int i = 0; i < mTargets->Count; ++i) {
                AttachTargetOption^ opt = mTargets[i];
                if (mActiveTargetFilterKind >= 0 && opt->Kind != mActiveTargetFilterKind) {
                    continue;
                }
                if (!String::IsNullOrEmpty(q) &&
                    opt->Label->IndexOf(q, StringComparison::OrdinalIgnoreCase) < 0) {
                    continue;
                }
                int row = mLstTargets->Items->Add(opt);
                if (opt->Kind == mSelectedTargetKind && opt->Index == mSelectedTargetIndex) {
                    selRow = row;
                }
            }
            if (selRow >= 0) {
                mLstTargets->SelectedIndex = selRow;
            } else if (mLstTargets->Items->Count > 0) {
                mLstTargets->SelectedIndex = 0;
                AttachTargetOption^ first = dynamic_cast<AttachTargetOption^>(mLstTargets->Items[0]);
                if (first) {
                    mSelectedTargetKind = first->Kind;
                    mSelectedTargetIndex = first->Index;
                }
            }
            mLstTargets->EndUpdate();
            mSuppressTargetEvents = false;
            if (mSkeletonCanvas) {
                mSkeletonCanvas->SetFilterKind(mActiveTargetFilterKind);
                mSkeletonCanvas->SetSelectedTarget(mSelectedTargetKind, mSelectedTargetIndex);
            }
        }

        void PopulateModels(String^ query) {
            if (!mLstModels) return;
            mSuppressModelEvents = true;
            mLstModels->BeginUpdate();
            mLstModels->Items->Clear();
            size_t totalFound = 0;
            MyArray<mex::DirEntryInfo> matches = mex::AppSession::Get().SearchFiles(
                NetToCharStr(query ? query : L""), ".model", 4000, &totalFound);
            String^ preferPath = !String::IsNullOrEmpty(mSelectedModelPath) ? mSelectedModelPath : mSuggestedModelPath;
            int selIdx = -1;
            for (const auto& it : matches) {
                String^ path = ToNetString(it.fullPath);
                int idx = mLstModels->Items->Add(path);
                if (!String::IsNullOrEmpty(preferPath) &&
                    String::Equals(path, preferPath, StringComparison::OrdinalIgnoreCase)) {
                    selIdx = idx;
                }
            }
            if (selIdx >= 0) {
                mLstModels->SelectedIndex = selIdx;
            } else if (mLstModels->Items->Count > 0) {
                mLstModels->SelectedIndex = 0;
            }
            mLstModels->EndUpdate();
            mSuppressModelEvents = false;

            if (mLblModelCount) {
                mLblModelCount->Text = String::Format(
                    MetroEXControls::UiStrings::T(L"{0} / {1} models", L"{0} из {1} моделей"),
                    matches.size(), totalFound);
            }
            if (mLstModels->SelectedItem != nullptr) {
                mCurrentPreviewPath = mLstModels->SelectedItem->ToString();
                if (mPreviewPanel && mPreviewPanel->IsInitialized()) {
                    LoadPreviewModel(mCurrentPreviewPath);
                }
            }
        }

        MetroModel* LoadModelFromVfs(String^ vfsPath) {
            if (String::IsNullOrEmpty(vfsPath)) return nullptr;
            MyHandle h = mex::AppSession::Get().ResolvePath(NetToCharStr(vfsPath));
            if (h == kInvalidHandle) return nullptr;
            MemStream stream = MetroFileSystem::Get().OpenFileStream(h);
            if (!stream) return nullptr;
            MetroModel* mdl = new MetroModel();
            if (!mdl->LoadFromData(stream, h) || mdl->GetNumMeshes() == 0) {
                MySafeDelete(mdl);
                return nullptr;
            }
            return mdl;
        }

        void LoadPreviewModel(String^ vfsPath) {
            if (!mPreviewPanel || mPreviewPanel->IsDisposed || !mPreviewPanel->IsInitialized()) return;
            mCurrentPreviewPath = vfsPath ? vfsPath : String::Empty;
            MetroModel* mdl = LoadModelFromVfs(mCurrentPreviewPath);
            if (!mdl) {
                mPreviewPanel->SetModel(nullptr);
                if (mLblPreviewStats) {
                    mLblPreviewStats->Text = MetroEXControls::UiStrings::T(L"Cannot load 3D preview", L"Не удалось загрузить 3D");
                }
                return;
            }
            const bool isDyn = mdl->IsAnimated();
            const size_t bones = (isDyn && mdl->GetSkeleton()) ? mdl->GetSkeleton()->GetNumBones() : 0;
            const size_t anims = mdl->GetNumMotions();
            mPreviewPanel->SetModel(mdl); // takes ownership
            mPreviewPanel->ForceRender();
            if (mLblPreviewStats) {
                mLblPreviewStats->Text = String::Format(
                    L"{0} \u2022 {1}v \u2022 {2}t \u2022 {3}b \u2022 {4}a",
                    isDyn ? MetroEXControls::UiStrings::T(L"Dynamic", L"Динам.") : MetroEXControls::UiStrings::T(L"Static", L"Статика"),
                    mPreviewPanel->GetActiveLodVertexCount(),
                    mPreviewPanel->GetActiveLodTriangleCount(),
                    bones, anims);
            }
        }

        void UpdateHostTargetHighlight() {
            if (mHostRenderPanel && !mHostRenderPanel->IsDisposed) {
                mHostRenderPanel->SetAttachTargetHighlight(true, mSelectedTargetKind, mSelectedTargetIndex);
            }
        }

        NumericUpDown^ MakeTransformNum(String^ name, int x, int y, int w, double minV, double maxV, double inc, int decimals, float initVal) {
            NumericUpDown^ n = gcnew NumericUpDown();
            n->Name = name;
            n->Location = Point(x, y);
            n->Size = System::Drawing::Size(w, 22);
            n->DecimalPlaces = decimals;
            n->Minimum = System::Decimal(minV);
            n->Maximum = System::Decimal(maxV);
            n->Increment = System::Decimal(inc);
            double clamped = (std::max)(minV, (std::min)(maxV, scast<double>(initVal)));
            n->Value = System::Decimal(clamped);
            n->BorderStyle = BorderStyle::FixedSingle;
            n->BackColor = MetroEXControls::MetroTheme::SurfaceInput;
            n->ForeColor = MetroEXControls::MetroTheme::TextPrimary;
            n->Font = MetroEXControls::MetroTheme::FontMono;
            n->ValueChanged += gcnew EventHandler(this, &DlgAttachModel::OnTransformValueChanged);
            return n;
        }

        void ApplyLiveTransformToHost() {
            if (mHostRenderPanel && !mHostRenderPanel->IsDisposed) {
                mHostRenderPanel->SetAttachedModelTransform(
                    this->AttachedRotXDeg, this->AttachedRotYDeg, this->AttachedRotZDeg,
                    this->AttachedPosX, this->AttachedPosY, this->AttachedPosZ);
            }
        }

        void ApplyLiveHostPreview() {
            if (!mHostRenderPanel || mHostRenderPanel->IsDisposed) return;
            if (!mChkLivePreview || !mChkLivePreview->Checked) return;
            if (!mLstModels || mLstModels->SelectedItem == nullptr) return;
            String^ path = mLstModels->SelectedItem->ToString();
            MetroModel* mdl = LoadModelFromVfs(path);
            if (mdl) {
                mHostRenderPanel->AttachModelEx(mdl, path, mSelectedTargetKind, mSelectedTargetIndex, mChkSyncAnim->Checked);
                this->ApplyLiveTransformToHost();
                mLivePreviewDirty = true;
                mLivePreviewApplied = true;
            }
        }

        void RestoreHostFromLivePreview() {
            if (!mLivePreviewDirty || !mHostRenderPanel || mHostRenderPanel->IsDisposed) return;
            mLivePreviewDirty = false;
            mLivePreviewApplied = false;
            if (!String::IsNullOrEmpty(mOrigAttachedPath)) {
                MetroModel* orig = LoadModelFromVfs(mOrigAttachedPath);
                if (orig) {
                    mHostRenderPanel->AttachModelEx(orig, mOrigAttachedPath, mOrigTargetKind, mOrigTargetIndex, mOrigSyncAnim);
                    mHostRenderPanel->SetAttachedModelTransform(mOrigRotX, mOrigRotY, mOrigRotZ, mOrigPosX, mOrigPosY, mOrigPosZ);
                } else {
                    mHostRenderPanel->DetachModel();
                }
            } else {
                mHostRenderPanel->DetachModel();
            }
        }

        void ShutdownPreviewAndRestore() {
            if (mCleanedUp) return;
            mCleanedUp = true;
            if (mHostRenderPanel && !mHostRenderPanel->IsDisposed) {
                mHostRenderPanel->SetAttachTargetHighlight(false, 0, -1);
            }
            if (!mCommitted) {
                RestoreHostFromLivePreview();
            }
            if (mPreviewPanel && !mPreviewPanel->IsDisposed) {
                mPreviewPanel->ShutdownGraphics();
            }
        }

        void OnTargetChipClicked(Object^ sender, EventArgs^) {
            Button^ b = dynamic_cast<Button^>(sender);
            if (!b || b->Tag == nullptr) return;
            mActiveTargetFilterKind = safe_cast<int>(b->Tag);
            UpdateTargetChipStyles();
            RebuildFilteredTargets();
            UpdateHostTargetHighlight();
            ApplyLiveHostPreview();
        }

        void OnAssetChipClicked(Object^ sender, EventArgs^) {
            Button^ b = dynamic_cast<Button^>(sender);
            if (!b || b->Tag == nullptr) return;
            mActiveAssetPresetIdx = safe_cast<int>(b->Tag);
            UpdateAssetChipStyles();
            String^ q = L"";
            switch (mActiveAssetPresetIdx) {
                case 0: q = L""; break;
                case 1: q = L"meshes\\dynamic\\"; break;
                case 2: q = L"attaches"; break;
                case 3: q = L"weapon"; break;
                case 4: q = L"meshes\\dynamic\\objects\\"; break;
                case 5: q = L"meshes\\dynamic\\human\\"; break;
            }
            mTxtFilter->Text = q;
        }

        void OnTargetFilterChanged(Object^, EventArgs^) {
            RebuildFilteredTargets();
            UpdateHostTargetHighlight();
        }

        void OnTargetSelectionChanged(Object^, EventArgs^) {
            if (mSuppressTargetEvents || !mLstTargets) return;
            AttachTargetOption^ opt = dynamic_cast<AttachTargetOption^>(mLstTargets->SelectedItem);
            if (!opt) return;
            const bool kindChanged = (mSelectedTargetKind != opt->Kind);
            mSelectedTargetKind = opt->Kind;
            mSelectedTargetIndex = opt->Index;
            if (kindChanged && mChkSyncAnim) {
                // Smart default: Root uses HUD co-animation sync; Bones/Locators/Aux default to rigid mount unless checked
                mChkSyncAnim->Checked = (opt->Kind == 0);
            }
            if (mSkeletonCanvas) {
                mSkeletonCanvas->SetSelectedTarget(mSelectedTargetKind, mSelectedTargetIndex);
            }
            UpdateHostTargetHighlight();
            ApplyLiveHostPreview();
        }

        void OnSkeletonCanvasTargetPicked(int kind, int idx) {
            mSelectedTargetKind = kind;
            mSelectedTargetIndex = idx;
            if (mChkSyncAnim) {
                mChkSyncAnim->Checked = (kind == 0);
            }
            // Select matching row in mLstTargets (expanding filter to All if hidden)
            int foundRow = -1;
            for (int i = 0; i < mLstTargets->Items->Count; ++i) {
                AttachTargetOption^ opt = dynamic_cast<AttachTargetOption^>(mLstTargets->Items[i]);
                if (opt && opt->Kind == kind && opt->Index == idx) {
                    foundRow = i;
                    break;
                }
            }
            if (foundRow < 0) {
                mActiveTargetFilterKind = -1;
                if (mTxtTargetFilter && mTxtTargetFilter->Text->Length > 0) {
                    mTxtTargetFilter->Text = String::Empty;
                }
                UpdateTargetChipStyles();
                RebuildFilteredTargets();
            } else {
                mSuppressTargetEvents = true;
                mLstTargets->SelectedIndex = foundRow;
                mLstTargets->TopIndex = (std::max)(0, foundRow - 2);
                mSuppressTargetEvents = false;
            }
            UpdateHostTargetHighlight();
            ApplyLiveHostPreview();
        }

        void OnFocusTargetClicked(Object^, EventArgs^) {
            if (mHostRenderPanel && !mHostRenderPanel->IsDisposed) {
                mHostRenderPanel->FocusAttachTarget(mSelectedTargetKind, mSelectedTargetIndex);
            }
        }

        void OnSkelViewFront(Object^, EventArgs^) { if (mSkeletonCanvas) mSkeletonCanvas->ResetViewPreset(0); }
        void OnSkelViewSide(Object^, EventArgs^)  { if (mSkeletonCanvas) mSkeletonCanvas->ResetViewPreset(1); }
        void OnSkelViewBack(Object^, EventArgs^)  { if (mSkeletonCanvas) mSkeletonCanvas->ResetViewPreset(2); }
        void OnSkelCenterClicked(Object^, EventArgs^) { if (mSkeletonCanvas) mSkeletonCanvas->CenterView(); }

        void UpdateLayersButtonState() {
            if (!mBtnSkelLayers || !mSkeletonCanvas) return;
            const uint32_t mask = mSkeletonCanvas->GetVisibleLayerMask();
            int hiddenLayers = 0;
            for (int b = 0; b < 10; ++b) {
                if ((mask & (1u << b)) == 0u) ++hiddenLayers;
            }
            const int hiddenTotal = hiddenLayers + mSkeletonCanvas->GetHiddenNodeCount();
            if (hiddenTotal > 0) {
                mBtnSkelLayers->Text = String::Format(
                    MetroEXControls::UiStrings::T(L"Layers (-{0})\u25BE", L"Слои (-{0})\u25BE"),
                    hiddenTotal);
                StyleChipButton(mBtnSkelLayers, true);
            } else {
                mBtnSkelLayers->Text = MetroEXControls::UiStrings::T(L"Layers\u25BE", L"Слои\u25BE");
                StyleChipButton(mBtnSkelLayers, false);
            }
        }

        void OnSkelLayersClicked(Object^, EventArgs^) {
            if (!mCtxLayers || !mBtnSkelLayers || !mSkeletonCanvas) return;
            const uint32_t mask = mSkeletonCanvas->GetVisibleLayerMask();
            for (int b = 0; b < 10; ++b) {
                if (mLayerItems[b]) {
                    mLayerItems[b]->Checked = ((mask & (1u << b)) != 0u);
                }
            }
            // Open aligned to the right edge of 'Layers' button so the menu stays cleanly inside the dialog frame
            mCtxLayers->Show(mBtnSkelLayers, Point(mBtnSkelLayers->Width, mBtnSkelLayers->Height + 2), ToolStripDropDownDirection::BelowLeft);
            mCtxLayers->Invalidate(true);
        }

        void OnLayersMenuClosing(Object^, ToolStripDropDownClosingEventArgs^ e) {
            if (e->CloseReason == ToolStripDropDownCloseReason::ItemClicked) {
                e->Cancel = true;
            }
        }

        void OnLayerBitItemClicked(Object^ sender, EventArgs^) {
            ToolStripMenuItem^ mi = dynamic_cast<ToolStripMenuItem^>(sender);
            if (!mi || mi->Tag == nullptr || !mSkeletonCanvas) return;
            const int bit = safe_cast<int>(mi->Tag);
            mSkeletonCanvas->ToggleLayerBit(bit);
            mi->Checked = ((mSkeletonCanvas->GetVisibleLayerMask() & (1u << bit)) != 0u);
            UpdateLayersButtonState();
            if (mCtxLayers) mCtxLayers->Invalidate(true);
        }

        void OnQuickHideFaceClicked(Object^, EventArgs^) {
            if (!mSkeletonCanvas) return;
            uint32_t mask = mSkeletonCanvas->GetVisibleLayerMask();
            mask &= ~(1u << 3); // BoneSection::Face = 3
            mSkeletonCanvas->SetVisibleLayerMask(mask);
            if (mLayerItems && mLayerItems[3]) mLayerItems[3]->Checked = false;
            UpdateLayersButtonState();
            if (mCtxLayers) mCtxLayers->Invalidate(true);
        }

        void OnHideSelectedNodeClicked(Object^, EventArgs^) {
            if (!mSkeletonCanvas) return;
            mSkeletonCanvas->HideSelectedNode();
            UpdateLayersButtonState();
            if (mCtxLayers) mCtxLayers->Invalidate(true);
        }

        void OnShowAllLayersClicked(Object^, EventArgs^) {
            if (!mSkeletonCanvas) return;
            mSkeletonCanvas->ShowAllNodesAndLayers();
            for (int b = 0; b < 10; ++b) {
                if (mLayerItems && mLayerItems[b]) mLayerItems[b]->Checked = true;
            }
            UpdateLayersButtonState();
            if (mCtxLayers) mCtxLayers->Invalidate(true);
        }

        void OnTransformValueChanged(Object^, EventArgs^) {
            if (mSuppressTransformEvents) return;
            if (mChkLivePreview && mChkLivePreview->Checked && mHostRenderPanel && !mHostRenderPanel->HasAttachedModel()) {
                this->ApplyLiveHostPreview();
            } else {
                this->ApplyLiveTransformToHost();
            }
        }

        void OnRotateY90Clicked(Object^, EventArgs^) {
            if (!mNumRotY) return;
            double cur = System::Decimal::ToDouble(mNumRotY->Value);
            cur += 90.0;
            if (cur > 180.0) cur -= 360.0;
            mNumRotY->Value = System::Decimal(cur);
        }

        void OnResetTransformClicked(Object^, EventArgs^) {
            mSuppressTransformEvents = true;
            if (mNumRotX) mNumRotX->Value = System::Decimal(0);
            if (mNumRotY) mNumRotY->Value = System::Decimal(0);
            if (mNumRotZ) mNumRotZ->Value = System::Decimal(0);
            if (mNumPosX) mNumPosX->Value = System::Decimal(0);
            if (mNumPosY) mNumPosY->Value = System::Decimal(0);
            if (mNumPosZ) mNumPosZ->Value = System::Decimal(0);
            mSuppressTransformEvents = false;
            this->ApplyLiveTransformToHost();
        }

        void OnFilterChanged(Object^, EventArgs^) {
            PopulateModels(mTxtFilter->Text);
        }

        void OnSearchClicked(Object^, EventArgs^) {
            PopulateModels(mTxtFilter->Text);
        }

        void OnModelSelectionChanged(Object^, EventArgs^) {
            if (mSuppressModelEvents || !mLstModels || mLstModels->SelectedItem == nullptr) return;
            String^ path = mLstModels->SelectedItem->ToString();
            LoadPreviewModel(path);
            ApplyLiveHostPreview();
        }

        void OnPreviewOptionChanged(Object^, EventArgs^) {
            ApplyLiveHostPreview();
        }

        void OnLivePreviewToggled(Object^, EventArgs^) {
            if (mChkLivePreview && mChkLivePreview->Checked) {
                ApplyLiveHostPreview();
            } else {
                RestoreHostFromLivePreview();
            }
        }

        void OnAddExtraClicked(Object^, EventArgs^) {
            if (!mHostRenderPanel || mHostRenderPanel->IsDisposed) return;
            if (!mLstModels || mLstModels->SelectedItem == nullptr) return;
            String^ path = mLstModels->SelectedItem->ToString();
            MetroModel* mdl = LoadModelFromVfs(path);
            if (!mdl) return;

            AttachTargetOption^ opt = dynamic_cast<AttachTargetOption^>(mLstTargets->SelectedItem);
            String^ lbl = opt ? opt->ShortName : L"root";
            const float rx = this->AttachedRotXDeg;
            const float ry = this->AttachedRotYDeg;
            const float rz = this->AttachedRotZDeg;
            const float px = this->AttachedPosX;
            const float py = this->AttachedPosY;
            const float pz = this->AttachedPosZ;
            bool added = false;
            if (mSelectedTargetKind == 1 && mSelectedTargetIndex >= 0) {
                added = mHostRenderPanel->AddBoneSubAttachment(mdl, path, mSelectedTargetIndex, lbl, true, mChkSyncAnim->Checked, false, px, py, pz, rx, ry, rz);
            } else if (mSelectedTargetKind == 2 && mSelectedTargetIndex >= 0) {
                added = mHostRenderPanel->AddSubAttachmentEx(mdl, path, mSelectedTargetIndex, lbl, true, mChkSyncAnim->Checked, false);
                if (added) mHostRenderPanel->SetLastSubAttachmentTransform(rx, ry, rz, px, py, pz);
            } else if (mSelectedTargetKind == 3 && mSelectedTargetIndex >= 0) {
                added = mHostRenderPanel->AddAuxBoneSubAttachment(mdl, path, mSelectedTargetIndex, lbl, true);
                if (added) mHostRenderPanel->SetLastSubAttachmentTransform(rx, ry, rz, px, py, pz);
            } else {
                added = mHostRenderPanel->AddWorldSubAttachment(mdl, path, lbl, true, mChkSyncAnim->Checked);
                if (added) mHostRenderPanel->SetLastSubAttachmentTransform(rx, ry, rz, px, py, pz);
            }

            if (added) {
                if (mBtnDetach) mBtnDetach->Enabled = true;
                if (mLblPreviewStats) {
                    mLblPreviewStats->Text = String::Format(
                        MetroEXControls::UiStrings::T(L"Added +{0} on {1} ({2} total)", L"Добавлено на {1} (всего слоёв: {2})"),
                        System::IO::Path::GetFileName(path), lbl, mHostRenderPanel->GetSubAttachmentCount());
                }
            }
        }

        void OnAutoMatchClicked(Object^, EventArgs^) {
            if (!String::IsNullOrEmpty(mSuggestedModelPath)) {
                mSelectedModelPath = mSuggestedModelPath;
                mSelectedTargetKind = 0;
                mSelectedTargetIndex = -1;
                mSyncAnimation = true;
                mDetachRequested = false;
                mCommitted = true;
                this->DialogResult = System::Windows::Forms::DialogResult::OK;
                this->Close();
            }
        }

        void OnAttachClicked(Object^, EventArgs^) {
            if (mLstModels && mLstModels->SelectedItem != nullptr) {
                mSelectedModelPath = mLstModels->SelectedItem->ToString();
                AttachTargetOption^ opt = dynamic_cast<AttachTargetOption^>(mLstTargets->SelectedItem);
                if (opt) {
                    mSelectedTargetKind = opt->Kind;
                    mSelectedTargetIndex = opt->Index;
                }
                mSyncAnimation = mChkSyncAnim ? mChkSyncAnim->Checked : false;
                mDetachRequested = false;
                mCommitted = true;
                this->DialogResult = System::Windows::Forms::DialogResult::OK;
                this->Close();
            }
        }

        void OnDetachClicked(Object^, EventArgs^) {
            mDetachRequested = true;
            mSelectedModelPath = String::Empty;
            mCommitted = true;
            if (mHostRenderPanel && !mHostRenderPanel->IsDisposed) {
                mHostRenderPanel->ClearSubAttachments();
            }
            this->DialogResult = System::Windows::Forms::DialogResult::OK;
            this->Close();
        }

        void OnCancelClicked(Object^, EventArgs^) {
            mCommitted = false;
            this->DialogResult = System::Windows::Forms::DialogResult::Cancel;
            this->Close();
        }

    private:
        const MetroModel*               mHostModel;
        RenderPanel^                    mHostRenderPanel;
        SkeletonPickerCanvas^           mSkeletonCanvas;
        RenderPanel^                    mPreviewPanel;
        Label^                          mLblPreviewStats;
        Label^                          mLblModelCount;
        Button^                         mBtnTgtAll;
        Button^                         mBtnTgtLoc;
        Button^                         mBtnTgtBone;
        Button^                         mBtnTgtAux;
        Button^                         mBtnTgtRoot;
        Button^                         mBtnFocusTarget;
        TextBox^                        mTxtTargetFilter;
        ListBox^                        mLstTargets;
        Button^                         mBtnCatAll;
        Button^                         mBtnCatDyn;
        Button^                         mBtnCatAtt;
        Button^                         mBtnCatWpn;
        Button^                         mBtnCatObj;
        Button^                         mBtnCatNpc;
        TextBox^                        mTxtFilter;
        ListBox^                        mLstModels;
        CheckBox^                       mChkSyncAnim;
        CheckBox^                       mChkLivePreview;
        Button^                         mBtnDetach;
        Button^                         mBtnAddExtra;
        Button^                         mBtnSkelLayers;
        System::Windows::Forms::ContextMenuStrip^ mCtxLayers;
        cli::array<ToolStripMenuItem^>^ mLayerItems;
        System::Windows::Forms::ToolTip^ mToolTip;
        System::Drawing::Font^          mChipFont;
        NumericUpDown^                  mNumRotX;
        NumericUpDown^                  mNumRotY;
        NumericUpDown^                  mNumRotZ;
        NumericUpDown^                  mNumPosX;
        NumericUpDown^                  mNumPosY;
        NumericUpDown^                  mNumPosZ;
        List<AttachTargetOption^>^      mTargets;
        int                             mActiveTargetFilterKind;
        int                             mActiveAssetPresetIdx;
        String^                         mOrigAttachedPath;
        int                             mOrigTargetKind;
        int                             mOrigTargetIndex;
        bool                            mOrigSyncAnim;
        float                           mOrigRotX;
        float                           mOrigRotY;
        float                           mOrigRotZ;
        float                           mOrigPosX;
        float                           mOrigPosY;
        float                           mOrigPosZ;
        String^                         mSelectedModelPath;
        String^                         mSuggestedModelPath;
        String^                         mCurrentPreviewPath;
        int                             mSelectedTargetKind;
        int                             mSelectedTargetIndex;
        bool                            mSyncAnimation;
        bool                            mDetachRequested;
        bool                            mCommitted;
        bool                            mLivePreviewDirty;
        bool                            mLivePreviewApplied;
        bool                            mCleanedUp;
        bool                            mSuppressTargetEvents;
        bool                            mSuppressModelEvents;
        bool                            mSuppressTransformEvents;
    };
}
