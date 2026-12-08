#include "../src/gear_policy.hpp"
#include <array>
#include <cstdio>
int main()
{
    struct Case { std::uint32_t tag; bool stowed_weapon, stowed_tool, hand; };
    constexpr std::array cases{
        Case{0x555efb8d,true,false,false}, Case{0x00ad047a,true,false,false},
        Case{0x754d9c3b,true,false,false}, Case{0xaee463ad,false,true,false},
        Case{0x9706055e,false,true,false}, Case{0x61a48e01,false,false,true},
        Case{0xe446a2ce,false,false,true}, Case{0x7fe3861a,false,false,false},
        Case{0,false,false,false}, Case{0xffffffff,false,false,false}};
    unsigned checked = 0;
    // Exhaust preferences, weapon/tool ownership and Photo Mode entry/exit.
    // Held traversal tools and unknown attachments must remain visible.
    for (unsigned flags = 0; flags < 32; ++flags)
    {
        const bool waist=flags&1, holstered=flags&2, held=flags&4, photo=flags&8, weapon=flags&16;
        for (const auto test : cases)
        {
            const bool expected=(waist && test.stowed_tool) ||
                (weapon && holstered && test.stowed_weapon) || (weapon && held && photo && test.hand);
            if (chloe_gear::hide_inventory_item(test.tag,weapon,waist?waist_accessories::all:0u,holstered,held,photo)!=expected) return 1;
            ++checked;
        }
    }
    if (!chloe_gear::is_stowed_piton_attachment(0x7fe3861a) ||
        chloe_gear::is_stowed_piton_attachment(0x61a48e01) ||
        chloe_gear::is_stowed_piton_attachment(0xe446a2ce) || chloe_gear::is_stowed_piton_attachment(0)) return 1;
    for(unsigned selected=0;selected<=waist_accessories::all;++selected)
    {
        if(waist_accessories::effective(true,selected)!=waist_accessories::all ||
           waist_accessories::effective(false,selected)!=selected)return 1;
        checked+=2;
        for(unsigned flags=0;flags<16;++flags)
        {
            const bool holstered=flags&1,held=flags&2,photo=flags&4,weapon=flags&8;
            for(const auto test:cases)
            {
                const bool expected=((selected&waist_accessories::grappling_hook)&&test.tag==0xaee463ad)||
                    ((selected&waist_accessories::flashlight)&&test.tag==0x9706055e)||
                    (weapon&&holstered&&test.stowed_weapon)||(weapon&&held&&photo&&test.hand);
                if(chloe_gear::hide_inventory_item(test.tag,weapon,selected,holstered,held,photo)!=expected)return 1;
                ++checked;
            }
        }
    }
    std::printf("PASS: %u equipment policy checks including independent toggles and Photo Mode exit.\n", checked+4);
}
