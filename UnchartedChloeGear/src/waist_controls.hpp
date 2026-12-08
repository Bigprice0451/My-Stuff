#pragma once
#include "../../UnchartedPhotoModeFix/src/waist_accessories.hpp"

namespace chloe_gear
{
// Gear remains the only settings owner. Read state again after a save attempt:
// an INI failure must not display a selection the native filters did not receive.
template<class GetMaster,class GetItems,class SaveMaster,class SaveItem>
void draw_waist_controls(GetMaster master,GetItems individual,SaveMaster save_master,SaveItem save_item,bool &save_failed)
{
    bool hide_all=master();
    if(ImGui::Checkbox("Hide waist accessories",&hide_all))save_failed=!save_master(hide_all);
    hide_all=master();
    const auto selected=waist_accessories::effective(hide_all,individual());
    ImGui::Indent();ImGui::BeginDisabled(hide_all);
    for(const auto &item:waist_accessories::items)
    {
        bool hidden=(selected&item.bit)!=0;
        if(ImGui::Checkbox(item.label,&hidden))save_failed=!save_item(item,hidden);
    }
    ImGui::EndDisabled();ImGui::Unindent();
}
}
