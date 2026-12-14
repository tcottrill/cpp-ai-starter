// SPDX-License-Identifier: MIT
#include "ui_document_view.h"
#include <cmath>
namespace UIDocument {
Vec2 CanvasView::ToDocument(Vec2 p) const { float s=std::isfinite(scale)&&scale>0?scale:1;return Vec2((p.x-origin.x)/s,(p.y-origin.y)/s); }
Vec2 CanvasView::ToView(Vec2 p) const { float s=std::isfinite(scale)&&scale>0?scale:1;return Vec2(origin.x+p.x*s,origin.y+p.y*s); }
void CanvasView::Append(const UIDrawList& source,UIDrawList& target) const {
    if(viewport.width<=0||viewport.height<=0||!std::isfinite(scale)||scale<=0)return;
    UIDrawList copy=source;
    auto rect=[&](Rect2D& r){auto p=ToView(Vec2(r.x,r.y));r=Rect2D(p.x,p.y,r.width*scale,r.height*scale);};
    for(auto& c:copy.CommandsMutable()) {
        // Keep source scope ranks and UVs; only canvas geometry is transformed.
        switch(c.type) {
        case UIDrawCommandType::Rect:rect(c.rect.rect);c.rect.style.cornerRadius*=scale;break;
        case UIDrawCommandType::Border:rect(c.border.rect);c.border.style.thickness*=scale;c.border.style.cornerRadius*=scale;break;
        case UIDrawCommandType::Text:rect(c.text.rect);c.text.style.scale*=scale;c.text.style.shadowOffset*=scale;break;
        case UIDrawCommandType::Line:c.line.p0=ToView(c.line.p0);c.line.p1=ToView(c.line.p1);c.line.style.thickness*=scale;break;
        case UIDrawCommandType::Circle:c.circle.center=ToView(c.circle.center);c.circle.radius*=scale;break;
        case UIDrawCommandType::CircleBorder:c.circleBorder.center=ToView(c.circleBorder.center);c.circleBorder.radius*=scale;c.circleBorder.style.thickness*=scale;break;
        case UIDrawCommandType::SpriteRect:rect(c.spriteRect.rect);break;
        case UIDrawCommandType::ClipPush:{auto& clip=c.clipPush.clipRect;auto p=ToView(Vec2(float(clip.x),float(clip.y)));clip.x=int(std::floor(p.x));clip.y=int(std::floor(p.y));clip.w=int(std::ceil(clip.w*scale));clip.h=int(std::ceil(clip.h*scale));break;}
        default:break;
        }
    }
    target.PushClip(viewport);target.Append(copy);target.PopClip();
}
}
