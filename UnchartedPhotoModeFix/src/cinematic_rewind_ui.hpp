#pragma once
#include "native_cinematic_rewind.hpp"

namespace cinematic_rewind_ui
{
inline const char *failure_text(native_cinematic_rewind::Failure failure)
{
    using F=native_cinematic_rewind::Failure;
    switch(failure)
    {
    case F::none:return "";
    case F::unsupported_scene:return "This scene does not support reverse playback.";
    case F::changed_scene:return "The cutscene changed. Play it again to start a new rewind range.";
    case F::not_frozen:return "Wait for the scene to finish pausing.";
    case F::sequence_boundary:return "Reverse reached the beginning of the loaded animation segment.";
    case F::unsupported_audio:return "This cutscene's audio cannot be restored safely yet.";
    case F::busy:return "Another scene adjustment is finishing.";
    case F::receiver:return "The animation did not accept this time. Playback is paused while its state is checked.";
    case F::refresh:return "The scene did not finish updating. Playback remains paused.";
    case F::attachment:return "Hair and clothing have not finished updating. Playback remains paused.";
    case F::audio_resume:return "Sound could not finish resuming. The scene remains paused; try Space again.";
    }
    return "Reverse playback is unavailable.";
}

// Only copied status is displayed. Native work is requested from the existing
// Photo update thread; drawing this panel never seeks or waits for animation.
inline void draw(const native_cinematic_rewind::Snapshot &state)
{
    using S=native_cinematic_rewind::Status;
    ImGui::Separator();
    ImGui::TextUnformatted("Cutscene rewind");
    ImGui::TextWrapped("Play a cutscene with Space, then hold Tab with Photo settings and this panel hidden to reverse. Release Tab or press Space to freeze that frame.");
    if(state.status==S::unavailable)
        ImGui::TextWrapped("Reverse playback is unavailable in this session.");
    else if(!state.scene.indirect)
        ImGui::TextWrapped("Play a supported cutscene in Photo Mode to begin a rewind range.");
    else
    {
        ImGui::Text("First recorded: %.2f s",state.lower_bound);
        if(state.acknowledged_serial)ImGui::Text("Last selected frame: %.2f s",state.current_time);
        if(state.waiting_attachments)ImGui::TextUnformatted("Updating hair and clothing...");
        else if(state.pending)ImGui::TextUnformatted("Updating the cutscene...");
        else if(state.status==S::lower_bound)ImGui::TextUnformatted("At the first recorded frame.");
    }
    if(state.failure==native_cinematic_rewind::Failure::attachment&&
        !state.completion.commit_started&&!state.receiver_attempted)
        ImGui::TextWrapped("Chloe and her attachments could not be prepared for this scene. No new rewind was applied.");
    else if(state.failure!=native_cinematic_rewind::Failure::none)
        ImGui::TextWrapped("%s",failure_text(state.failure));
    ImGui::TextWrapped("Save the chosen face in the Expressions tab. Reverse is limited to the supported, currently loaded cutscene animation.");
    if(ImGui::TreeNode("Rewind diagnostics"))
    {
        ImGui::Text("Request %llu | Completed %llu | Actors %u",
            static_cast<unsigned long long>(state.serial),static_cast<unsigned long long>(state.acknowledged_serial),state.actors);
        ImGui::Text("Native phases: %u / %u / %u",state.completion.completed[0],state.completion.completed[1],state.completion.completed[2]);
        ImGui::Text("Sound restoration pending: %s",state.audio_restore_required?"yes":"no");
        ImGui::TreePop();
    }
}
}
