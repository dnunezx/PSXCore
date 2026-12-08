/* Continue the native active-menu state with the selected input action. */
    .text
    .set noreorder
    .globl np_igr_menu_input
np_igr_menu_input:
    addiu $sp,$sp,-32
    jal np_igr_menu_buttons
    addiu $a0,$s0,-22144
    addiu $sp,$sp,32
    addiu $a0,$s0,-22144
    j 0x2264c8
    or $v1,$v0,$zero
