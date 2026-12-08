// Build tool only. Compile the actual deployed FX through the pinned ReShade
// parser and Microsoft's DXBC compiler. Does not create a GPU or launch a game.
#include "effect_parser.hpp"
#include "effect_preprocessor.hpp"
#include "effect_codegen.hpp"
#include <iostream>
#include <memory>
#include <filesystem>
#include <fstream>

int main(int argc, char **argv)
{
    if (argc != 2 && (argc != 4 || std::string(argv[2]) != "--emit-directory"))
    { std::cerr << "Usage: compile_hdr_effect <ChloeHDR.fx> [--emit-directory <private test output>]\n"; return 2; }
    const std::filesystem::path output = argc == 4 ? argv[3] : "";
    if (!output.empty()) std::filesystem::create_directories(output);
    for (int colour : {0, 1, 2, 3, 4})
    {
        reshadefx::preprocessor pp;
        pp.add_macro_definition("BUFFER_COLOR_SPACE", std::to_string(colour));
        if (!pp.append_file(argv[1])) { std::cerr << pp.errors(); return 1; }
        std::unique_ptr<reshadefx::codegen> compiler(reshadefx::create_codegen_dxbc(50, false, false, 3));
        reshadefx::parser parser;
        if (!parser.parse(pp.output(), compiler.get()))
        { std::cerr << pp.errors() << parser.errors(); return 1; }
        for (const auto &entry : compiler->module().entry_points)
        {
            std::string code, assembly, errors;
            if (!compiler->assemble_code_for_entry_point(entry.first, code, assembly, errors))
            { std::cerr << errors; return 1; }
            if (!errors.empty()) std::cerr << errors;
            std::cout << "Colour space " << colour << ": " << entry.first << " compiled (" << code.size() << " bytes)\n";
            if (colour == 0 && !output.empty())
            {
                std::ofstream file(output / (entry.first + ".cso"), std::ios::binary);
                file.write(code.data(), code.size());
                if (!file) { std::cerr << "Could not write test shader\n"; return 1; }
            }
        }
        if (colour == 0 && !output.empty())
        {
            std::ofstream file(output / "uniform-layout.txt");
            for (const auto &uniform : compiler->module().uniforms)
                file << uniform.name << ' ' << uniform.offset << '\n';
            if (!file) { std::cerr << "Could not write uniform layout\n"; return 1; }
        }
    }
}
