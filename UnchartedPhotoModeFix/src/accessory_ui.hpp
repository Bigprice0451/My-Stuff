#pragma once
#include "native_accessory_lock.hpp"
#include "gear_controls.hpp"
#include <string>
namespace accessory
{
class Panel
{
  public:
    void draw(Runtime &runtime)
    {
        chloe_gear::controls::draw();
        ImGui::Separator();
        ImGui::TextWrapped("Lock hair to her head or the necklace to her chest, then move and pose Chloe. Unlock to "
                           "resume physics. Space or leaving Photo Mode also releases the locks.");
        for (bool hair : std::array<bool, 2>{true, false})
        {
            ImGui::PushID(hair ? 0 : 1);
            ImGui::Separator();
            ImGui::TextUnformatted(hair ? "Hair" : "Necklace");
            const auto view = runtime.view(hair);
            bool locked = view.requested;
            bool hidden = view.hidden;
            ImGui::BeginDisabled(!view.available || !view.visibility_available);
            if (ImGui::Checkbox(hair ? "Hide hair" : "Hide necklace", &hidden))
                runtime.set_hidden(hair, hidden);
            ImGui::EndDisabled();
            if (!view.visibility_available)
                ImGui::TextWrapped("Hide/Show needs the matching Chloe Equipment Visibility add-on.");
            ImGui::BeginDisabled(!view.available && !locked);
            if (ImGui::Checkbox(hair ? "Lock hair physics" : "Lock necklace physics", &locked))
                runtime.request(hair, locked);
            ImGui::EndDisabled();
            switch (view.status)
            {
            case Runtime::Status::waiting:
                ImGui::TextWrapped("Waiting for the accessory's frozen shape.");
                break;
            case Runtime::Status::locked:
                ImGui::TextUnformatted(hair ? "Locked to her head" : "Locked to her chest");
                break;
            case Runtime::Status::releasing:
                ImGui::TextUnformatted("Restoring native physics");
                break;
            case Runtime::Status::changed:
                ImGui::TextWrapped("The accessory changed. Lock it again to capture its current shape.");
                break;
            default:
                break;
            }
            if (ImGui::CollapsingHeader("Adjust placement"))
            {
                ImGui::BeginDisabled(view.status != Runtime::Status::locked);
                auto offset = view.offset;
                bool changed = false;
                for (unsigned type = 0; type < 3; ++type)
                {
                    ImGui::PushID(static_cast<int>(type));
                    ImGui::TextUnformatted(type == 0   ? "Position (centimetres)"
                                           : type == 1 ? "Rotation (degrees)"
                                                       : "Rotation pivot (centimetres)");
                    if (type == 2)
                        ImGui::TextWrapped("Choose the point around which the accessory turns.");
                    for (unsigned axis = 0; axis < 3; ++axis)
                    {
                        ImGui::PushID(static_cast<int>(axis));
                        float value = type == 1 ? offset.rotation[axis]
                                                : (type == 0 ? offset.translation[axis] : offset.pivot[axis]) * 100.f;
                        ImGui::SetNextItemWidth(-80.f);
                        bool edited =
                            ImGui::SliderFloat("##slider", &value, type == 1 ? -180.f : -20.f, type == 1 ? 180.f : 20.f,
                                               type == 1 ? "%.2f degrees" : "%.2f cm");
                        ImGui::SameLine();
                        ImGui::TextUnformatted(axis == 0 ? "X" : axis == 1 ? "Y" : "Z");
                        ImGui::SetNextItemWidth(-80.f);
                        edited = ImGui::InputFloat("##number", &value, 0, 0, "%.3f") || edited;
                        ImGui::SameLine();
                        if (ImGui::SmallButton("Reset"))
                        {
                            value = 0;
                            edited = true;
                        }
                        if (edited)
                        {
                            if (type == 1)
                                offset.rotation[axis] = value;
                            else if (type == 0)
                                offset.translation[axis] = value * .01f;
                            else
                                offset.pivot[axis] = value * .01f;
                            changed = true;
                        }
                        ImGui::PopID();
                    }
                    ImGui::PopID();
                }
                if (ImGui::Button("Reset placement"))
                {
                    runtime.restore_captured_shape(hair);
                    offset = {};
                    changed = false;
                }
                if (changed && !runtime.set_offset(hair, offset))
                    message_ = "That placement exceeds the supported range. The previous placement was kept.";
                ImGui::EndDisabled();
            }

            ImGui::PopID();
        }
        if (!message_.empty())
            ImGui::TextWrapped("%s", message_.c_str());
    }

  private:
    std::string message_;
};
} // namespace accessory
