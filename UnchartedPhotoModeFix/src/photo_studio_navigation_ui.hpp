#pragma once
#include "photo_studio_sections.hpp"
#include <cstring>

namespace photo_studio_sections
{
class Menu
{
public:
    void draw(Navigation &navigation)
    {
        navigation.observe_draw();
        ImGui::SetNextItemWidth(-1.0f);
        if(!ImGui::BeginCombo("##go_to_section",label(navigation.selected),ImGuiComboFlags_HeightLargest))
        {
            navigation.close();pressed_=-1;dragged_=false;return;
        }
        navigation.open();
        bool close=false;int moved=-1,destination=-1;
        for(const auto section:navigation.draft())
        {
            const auto id=static_cast<int>(section);
            const bool activated=ImGui::Selectable(label(section),section==navigation.selected,ImGuiSelectableFlags_NoAutoClosePopups);
            const bool clicked=ImGui::IsItemClicked();
            const bool hovered=ImGui::IsItemHovered();
            if(clicked){pressed_=id;dragged_=false;}
            if(ImGui::BeginDragDropSource())
            {
                dragged_=true;
                ImGui::SetDragDropPayload("PHOTO_STUDIO_SECTION",&id,sizeof(id));
                ImGui::TextUnformatted(label(section));
                ImGui::EndDragDropSource();
            }
            if(ImGui::BeginDragDropTarget())
            {
                if(const auto payload=ImGui::AcceptDragDropPayload("PHOTO_STUDIO_SECTION"))
                    if(payload->DataSize==sizeof(int)){std::memcpy(&moved,payload->Data,sizeof(moved));destination=id;}
                ImGui::EndDragDropTarget();
            }
            // Selectable may activate on mouse-down. Wait for release so a
            // press can become a drag without selecting or closing the menu.
            const bool mouse_select=ImGui::IsMouseReleased(ImGuiMouseButton_Left)&&pressed_==id&&hovered&&!dragged_;
            const bool keyboard_select=activated&&!clicked&&!ImGui::IsMouseDown(ImGuiMouseButton_Left)&&pressed_<0;
            if(mouse_select||keyboard_select){navigation.selected=section;navigation.select_next=true;close=true;}
        }
        if(moved>=0&&moved<8&&destination>=0)navigation.move(static_cast<Section>(moved),static_cast<Section>(destination));
        if(ImGui::IsMouseReleased(ImGuiMouseButton_Left)){pressed_=-1;dragged_=false;}
        ImGui::Separator();
        ImGui::TextDisabled("Drag to reorder; close to apply.");
        if(ImGui::Selectable("Reset to default order",false,ImGuiSelectableFlags_NoAutoClosePopups))
        {navigation.reset();close=true;}
        if(ImGui::IsKeyPressed(ImGuiKey_Escape))close=true;
        if(close){ImGui::CloseCurrentPopup();navigation.close();pressed_=-1;dragged_=false;}
        ImGui::EndCombo();
    }
private:
    int pressed_=-1;
    bool dragged_=false;
};

template<class Draw> void draw_tabs(Navigation &navigation,Draw draw)
{
    // ImGui caches tab order under the bar ID. A new permutation gets a new
    // bar identity, while stable section IDs preserve the selected content.
    ImGui::PushID(static_cast<int>(navigation.order_id()));
    // The main section dropdown already selects, reorders and resets sections.
    // Keep scrolling for narrow windows without a second tab-list dropdown.
    if(ImGui::BeginTabBar("##photo_studio_sections",ImGuiTabBarFlags_FittingPolicyScroll))
    {
        const auto wanted=navigation.selected;
        for(const auto section:navigation.order())
        {
            const auto flags=ImGuiTabItemFlags_NoReorder|((navigation.select_next&&wanted==section)?ImGuiTabItemFlags_SetSelected:0);
            if(ImGui::BeginTabItem(label(section),nullptr,flags))
            {
                if(!navigation.select_next||wanted==section)navigation.selected=section;
                draw(section);
                ImGui::EndTabItem();
            }
        }
        ImGui::EndTabBar();navigation.select_next=false;
    }
    ImGui::PopID();
}
}
