/* Native leaf-call replacements. Retain the POPS result and untouched
 * volatile registers, including the high halves of the EE GPRs. */
    .text
    .set noreorder
    .set noat

    .macro NP_DISPLAY_HOOK name,helper,tail=0
    .globl \name
\name:
    addiu $sp,$sp,-320
    sq $ra,0($sp)
    sq $at,16($sp)
    sq $v0,32($sp)
    sq $v1,48($sp)
    sq $a0,64($sp)
    sq $a1,80($sp)
    sq $a2,96($sp)
    sq $a3,112($sp)
    sq $8,128($sp)
    sq $9,144($sp)
    sq $10,160($sp)
    sq $11,176($sp)
    sq $12,192($sp)
    sq $13,208($sp)
    sq $14,224($sp)
    sq $15,240($sp)
    sq $24,256($sp)
    sq $25,272($sp)
    mflo $8
    mfhi $9
    sd $8,288($sp)
    sd $9,296($sp)
    jal \helper
    or $a0,$v0,$zero
    ld $8,288($sp)
    ld $9,296($sp)
    mtlo $8
    mthi $9
    lq $ra,0($sp)
    lq $at,16($sp)
    lq $v0,32($sp)
    lq $v1,48($sp)
    lq $a0,64($sp)
    lq $a1,80($sp)
    lq $a2,96($sp)
    lq $a3,112($sp)
    lq $8,128($sp)
    lq $9,144($sp)
    lq $10,160($sp)
    lq $11,176($sp)
    lq $12,192($sp)
    lq $13,208($sp)
    lq $14,224($sp)
    lq $15,240($sp)
    lq $24,256($sp)
    lq $25,272($sp)
    .if \tail
    j \tail
    .else
    jr $ra
    .endif
    addiu $sp,$sp,320
    .endm

    NP_DISPLAY_HOOK np_display_mode_hook,np_display_publish_mode
    /* The in-game return chord has matched, and the gameplay surface is
     * still selected. Capture it before the native menu changes video mode. */
    NP_DISPLAY_HOOK np_display_position_hook,np_display_capture_position,0x214480

    .globl np_display_buffer_hook
np_display_buffer_hook:
    /* Scanout blending and trimming need special handling when requested.
     * Replay the two stock writes directly for ordinary buffer updates. */
    addiu $sp,$sp,-16
    sq $a1,0($sp)
    lui $a1,%hi(np_display_buffer_override)
    lw $a1,%lo(np_display_buffer_override)($a1)
    bnez $a1,np_display_override_buffer_tail
    lq $a1,0($sp)
    addiu $sp,$sp,16
    sd $v0,0($a2)
    jr $ra
    sd $v0,0($a3)
np_display_override_buffer_tail:
    addiu $sp,$sp,16

    NP_DISPLAY_HOOK np_display_override_buffer,np_display_publish_buffer

    .globl np_display_prepare_hook
np_display_prepare_hook:
    lui $v0,%hi(np_display_upload_pending)
    lw $v0,%lo(np_display_upload_pending)($v0)
    beqz $v0,1f
    nop
    addiu $sp,$sp,-16
    sd $ra,0($sp)
    jal np_display_prepare_scanlines
    nop
    ld $ra,0($sp)
    addiu $sp,$sp,16
1:
    j 0x2263a0
    nop
