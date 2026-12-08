#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace photo_studio_sections
{
// Stable identities are shared by navigation, rendering and the saved order.
enum class Section : unsigned char { poses, camera, position, pose_editor, expressions, accessories, image_quality, photo_mode };
inline constexpr std::array labels={"Poses","Camera","Position","Pose editor","Expressions","Character","Image quality","Photo Mode"};
inline constexpr std::array<std::wstring_view,8> keys={L"poses",L"camera",L"position",L"pose_editor",L"expressions",L"accessories",L"image_quality",L"photo_mode"};
using Order=std::array<Section,8>;
inline constexpr Order default_order={Section::camera,Section::accessories,Section::position,Section::poses,
    Section::pose_editor,Section::expressions,Section::photo_mode,Section::image_quality};
inline const char *label(Section section){return labels[static_cast<unsigned>(section)];}

inline Order parse(std::wstring_view text)
{
    Order result{};unsigned seen=0;
    for(unsigned i=0;i<result.size();++i)
    {
        const auto end=text.find(L',');const auto key=text.substr(0,end);
        const auto found=std::find(keys.begin(),keys.end(),key);
        if(found==keys.end()||(i+1==result.size())!=(end==text.npos))return default_order;
        const auto index=static_cast<unsigned>(found-keys.begin());
        if(seen&(1u<<index))return default_order;
        seen|=1u<<index;result[i]=static_cast<Section>(index);
        if(end!=text.npos)text.remove_prefix(end+1);
    }
    return result;
}
inline std::wstring serialize(const Order &order)
{
    std::wstring result;
    for(const auto section:order){if(!result.empty())result+=L',';result+=keys[static_cast<unsigned>(section)];}
    return result;
}

class Navigation
{
public:
    void load(std::wstring_view text){order_=draft_=parse(text);}
    const Order &order()const{return order_;}
    const Order &draft()const{return draft_;}
    bool menu_open()const{return open_;}
    Section selected=Section::camera;
    bool select_next=true;
    void open(){if(!open_){draft_=order_;open_=true;}}
    void move(Section source,Section target)
    {
        if(!open_)return;
        auto from=std::find(draft_.begin(),draft_.end(),source),to=std::find(draft_.begin(),draft_.end(),target);
        if(from==draft_.end()||to==draft_.end())return;
        if(from<to)std::rotate(from,from+1,to+1);
        else if(to<from)std::rotate(to,from,from+1);
    }
    void reset(){if(open_)draft_=default_order;}
    void close()
    {
        if(!open_)return;
        open_=false;
        if(order_!=draft_){order_=draft_;changed_=true;select_next=true;}
    }
    bool take_changed(){const bool result=changed_;changed_=false;return result;}
    void observe_draw(){last_draw_=frame_;}
    // The render callback can disappear when Home closes ReShade, the window
    // collapses or another ReShade page is selected. Commit that closure too.
    void next_frame(){++frame_;if(open_&&frame_-last_draw_>1)close();}
    unsigned order_id()const
    {
        unsigned result=0;for(const auto section:order_)result=(result<<3)|static_cast<unsigned>(section);
        return result;
    }
private:
    Order order_=default_order,draft_=default_order;
    bool open_=false,changed_=false;
    std::uint64_t frame_=0,last_draw_=0;
};
}
