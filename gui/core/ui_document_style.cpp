// SPDX-License-Identifier: MIT
#include "ui_document_style.h"
#include <algorithm>
#include <cmath>
namespace UIDocument {
namespace {
float Encode(float v) { return v <= .0031308f ? 12.92f*v : 1.055f*std::pow(v,1.f/2.4f)-.055f; }
template<class T,class Access> void Add(std::vector<StyleField>& out,const std::string& name,const char* type,float low,float high,Access access)
{
    out.push_back({name,type,low,high,
        [access](const ScreenTheme& t)->Json { return access(const_cast<ScreenTheme&>(t)); },
        [access](ScreenTheme& t,const Json& v) { access(t)=v.get<T>(); }});
}
template<class Access> void Color(std::vector<StyleField>& out,const std::string& name,Access access)
{
    out.push_back({name,"color",0,1,
        [access](const ScreenTheme& t)->Json { auto v=access(const_cast<ScreenTheme&>(t)); return Json::array({Encode(v.x),Encode(v.y),Encode(v.z),v.w}); },
        [access](ScreenTheme& t,const Json& j) { access(t)=SRGB(j[0].get<float>(),j[1].get<float>(),j[2].get<float>(),j[3].get<float>()); }});
}
}
const std::vector<StyleField>& StyleFields()
{
    static const auto fields=[] {
        std::vector<StyleField> out;
#define NUMBER(name,member,lo,hi) Add<float>(out,name,"number",lo,hi,[](ScreenTheme& t)->float& { return t.member; })
#define COLOR(name,member) Color(out,name,[](ScreenTheme& t)->Vec4& { return t.member; })
        NUMBER("text.scale",colors.textScale,.25f,4.f);
        COLOR("text.color",colors.bodyText); COLOR("text.value",colors.valueText); COLOR("text.title",colors.titleText);
        COLOR("text.disabled",colors.disabledText); COLOR("window.titleFill",colors.titleBarFill); COLOR("separator.color",colors.separatorColor);
        COLOR("modal.dim",colors.overlay.modalDimColor);
        NUMBER("panel.border",colors.panel.borderThickness,0,16); NUMBER("panel.titleHeight",colors.panel.titleHeight,16,100);
        NUMBER("button.border",colors.button.borderThickness,0,16);
        NUMBER("row.height",colors.row.height,8,200); NUMBER("row.gap",colors.row.gap,0,100);
        NUMBER("slider.trackHeight",sliderTrackHeight,0,100); NUMBER("slider.thumbWidth",sliderThumbWidth,0,100);
        NUMBER("slider.thumbHeight",sliderThumbHeight,0,100); NUMBER("slider.thumbInset",sliderThumbCenterInset,0,100);
#define EDGES(prefix,member) NUMBER(prefix ".left",member.left,0,200); NUMBER(prefix ".top",member.top,0,200); NUMBER(prefix ".right",member.right,0,200); NUMBER(prefix ".bottom",member.bottom,0,200)
        EDGES("button.padding",colors.button.padding); EDGES("panel.padding",colors.panel.innerPadding);
#undef EDGES
#define STATES(prefix,member) \
        COLOR(prefix ".normalFill",member.normalFill); COLOR(prefix ".hoveredFill",member.hoveredFill); COLOR(prefix ".pressedFill",member.pressedFill); COLOR(prefix ".selectedFill",member.selectedFill); COLOR(prefix ".disabledFill",member.disabledFill); \
        COLOR(prefix ".normalBorder",member.normalBorder); COLOR(prefix ".hoveredBorder",member.hoveredBorder); COLOR(prefix ".pressedBorder",member.pressedBorder); COLOR(prefix ".selectedBorder",member.selectedBorder); COLOR(prefix ".disabledBorder",member.disabledBorder); \
        COLOR(prefix ".normalText",member.normalText); COLOR(prefix ".hoveredText",member.hoveredText); COLOR(prefix ".pressedText",member.pressedText); COLOR(prefix ".selectedText",member.selectedText); COLOR(prefix ".disabledText",member.disabledText)
        STATES("button",colors.button.colors); STATES("panel",colors.panel.colors); STATES("row",colors.row.colors);
        STATES("scrollbar.track",colors.scrollbar.trackColors); STATES("scrollbar.thumb",colors.scrollbar.thumbColors);
#undef STATES
        auto skin=[&](const std::string& prefix,UIChromeSkin ScreenTheme::* member) {
            auto boolean=[&](const char* name,bool UIChromeSkin::* field) { Add<bool>(out,prefix+name,"bool",0,1,[=](ScreenTheme& t)->bool& { return (t.*member).*field; }); };
            auto text=[&](const char* name,std::string UIChromeSkin::* field) { Add<std::string>(out,prefix+name,"string",0,0,[=](ScreenTheme& t)->std::string& { return (t.*member).*field; }); };
            auto number=[&](const char* name,float UIChromeSkin::* field) { Add<float>(out,prefix+name,"number",0,4,[=](ScreenTheme& t)->float& { return (t.*member).*field; }); };
            boolean(".enabled",&UIChromeSkin::enabled); boolean(".nineSlice",&UIChromeSkin::isNinePatch);
            text(".atlas",&UIChromeSkin::atlasName); text(".region",&UIChromeSkin::regionName);
            text(".hoverRegion",&UIChromeSkin::hoverRegionName); text(".pressedRegion",&UIChromeSkin::pressedRegionName); text(".selectedRegion",&UIChromeSkin::selectedRegionName);
            number(".brightness",&UIChromeSkin::normalBrightness); number(".hoverBrightness",&UIChromeSkin::hoverBrightness); number(".pressedBrightness",&UIChromeSkin::pressedBrightness); number(".selectedBrightness",&UIChromeSkin::selectedBrightness);
            Add<int>(out,prefix+".contentInset","number",0,128,[=](ScreenTheme& t)->int& { return (t.*member).contentInset; });
            for (int i=0;i<4;++i) Add<int>(out,prefix+".border"+std::to_string(i),"number",0,256,[=](ScreenTheme& t)->int& { return (t.*member).border[i]; });
        };
        skin("button.skin",&ScreenTheme::buttonSkin); skin("panel.skin",&ScreenTheme::panelSkin);
        skin("slider.trackSkin",&ScreenTheme::sliderTrackSkin); skin("slider.thumbSkin",&ScreenTheme::sliderThumbSkin);
        skin("checkbox.frameSkin",&ScreenTheme::checkboxFrameSkin); skin("checkbox.checkSkin",&ScreenTheme::checkboxCheckSkin);
        skin("radio.frameSkin",&ScreenTheme::radioFrameSkin); skin("radio.dotSkin",&ScreenTheme::radioDotSkin);
        skin("tabs.headSkin",&ScreenTheme::tabHeadSkin); skin("tabs.pageSkin",&ScreenTheme::tabPageSkin);
        skin("dropdown.skin",&ScreenTheme::optionButtonSkin); skin("scrollbar.trackSkin",&ScreenTheme::scrollbarTrackSkin); skin("scrollbar.thumbSkin",&ScreenTheme::scrollbarThumbSkin);
#undef NUMBER
#undef COLOR
        return out;
    }();
    return fields;
}
bool ApplyStyle(ScreenTheme& theme,const Json& values,Diagnostics* errors)
{
    Diagnostics local;
    if (!values.is_object()) { if(errors) errors->push_back({"","style","Expected style object"}); return false; }
    auto candidate=theme;
    for (auto i=values.begin();i!=values.end();++i) {
        const auto& fields=StyleFields();
        auto field=std::find_if(fields.begin(),fields.end(),[&](const StyleField& f) { return f.name==i.key(); });
        bool valid=field!=fields.end();
        if (valid) {
            const auto& v=i.value();
            if(field->type=="number") valid=v.is_number() && std::isfinite(v.get<float>()) && v.get<float>()>=field->minimum && v.get<float>()<=field->maximum;
            else if(field->type=="color") { valid=v.is_array()&&v.size()==4; if(valid) for(const auto& c:v) valid=valid&&c.is_number()&&std::isfinite(c.get<float>())&&c.get<float>()>=0&&c.get<float>()<=1; }
            else if(field->type=="bool") valid=v.is_boolean();
            else valid=v.is_string();
        }
        if (!valid) local.push_back({"",i.key(),"Unsupported property or invalid style value"});
        else field->write(candidate,i.value());
    }
    if(errors) errors->insert(errors->end(),local.begin(),local.end());
    if(!local.empty()) return false;
    theme=std::move(candidate); return true;
}
}
