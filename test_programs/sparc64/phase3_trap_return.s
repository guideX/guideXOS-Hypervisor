/*
 * Human-readable SPARC V9 guest listings for the Phase 3 images.
 *
 * The images are emitted reproducibly by generate_phase3_fixtures.py. That
 * generator writes authentic big-endian Format 3 words and zero-filled .org
 * gaps; no host callback repairs or returns from a guest instruction.
 */

/* phase3_done.bin */
.org 0x000
        illtrap 1
        add     %g0, 0x11, %g1       /* resumed guest */
        add     %g1, 1, %g2
.org 0x200                           /* TT=0x10 trap vector */
        rdpr    %tpc, %o2
        rdpr    %tnpc, %o3
        rdpr    %tstate, %o4
        rdpr    %tt, %o5
        rdpr    %tl, %o6
        done
        add     %g0, 0x77, %o7       /* skipped after DONE */

/* phase3_delay_done.bin */
.org 0x000
        jmpl    %g1, %o0
        illtrap 2                     /* delayed slot traps after link commit */
.org 0x020
        add     %g5, 1, %g5           /* pending jump target */
.org 0x200
        done
        add     %g6, 1, %g6           /* skipped after DONE */

/* phase3_delay_retry.bin */
.org 0x000
        jmpl    %g1, %o0
        illtrap 7                     /* delayed slot exception */
.org 0x020
        add     %g5, 1, %g5           /* pending jump target */
.org 0x200
        retry                         /* restores nonsequential PC/nPC=4/0x20 */
        add     %g6, 1, %g6           /* skipped after RETRY */

/* phase3_retry_repair.bin */
.org 0x000
        jmpl    %l0, %o0              /* %l0 initially contains 0x301 */
        add     %l1, 1, %l1           /* executes once after successful retry */
.org 0x304
        add     %l2, 1, %l2
.org 0x680                           /* TT=0x34 trap vector */
        add     %l0, 3, %l0           /* guest repairs target to 0x304 */
        retry
        add     %g6, 1, %g6           /* skipped after RETRY */

/* phase3_retry_repeat.bin */
.org 0x000
        jmpl    %l0, %o0              /* %l0 remains unaligned */
        add     %l1, 1, %l1           /* suppressed on every fault */
.org 0x680
        retry                         /* bounded host loop observes same trap */
        add     %l3, 1, %l3           /* skipped after RETRY */

/* phase3_modify_context.bin */
.org 0x000
        illtrap 3
.org 0x020
        add     %l0, 1, %l1
        add     %g0, 1, %g5
.org 0x200
        rdpr    %tpc, %g1
        wrpr    %g0, 0x303, %tpc     /* low two alignment bits are not writable */
        rdpr    %tpc, %g4
        wrpr    %g2, %g3, %tnpc      /* %g2 XOR %g3 = 0x20 */
        rdpr    %tnpc, %g7
        wrpr    %g5, %g6, %tstate    /* guest-supplied XOR delta */
        rdpr    %tstate, %o0
        done                         /* ignores modified TPC, uses TNPC */
        add     %g0, 0x66, %l4       /* skipped after DONE */

/* phase3_nested_done.bin */
.org 0x000
        illtrap 4
        add     %g1, 1, %g1           /* original guest resumes */
.org 0x200
        add     %l0, 1, %l0           /* outer handler */
        illtrap 5                     /* nested trap at TL1 */
        add     %l1, 1, %l1           /* outer handler resumes here */
        done
        add     %o7, 1, %o7           /* skipped after outer DONE */
.org 0x4200                         /* TL2 vector: 0x4000 + TT 0x10 vector */
        add     %l2, 1, %l2
        done
        add     %l3, 1, %l3           /* skipped after inner DONE */

/* phase3_nested_retry.bin */
.org 0x000
        illtrap 8
        add     %g1, 1, %g1           /* original guest resumes */
.org 0x200
        jmpl    %l0, %o0              /* initially 0x301, faults at TL1 */
        add     %l1, 1, %l1
.org 0x304
        add     %l2, 1, %l2           /* corrected nested retry target */
        done                         /* returns from outer TL1 trap */
        add     %o7, 1, %o7           /* skipped after outer DONE */
.org 0x4680                         /* TL2 vector for TT=0x34 */
        add     %l0, 3, %l0           /* repair shared window source */
        retry                         /* returns to outer handler's JMPL */
        add     %l3, 1, %l3           /* skipped after inner RETRY */

/* phase3_state_restore.bin */
.org 0x000
        illtrap 6
        add     %g0, 0x55, %g5
        add     %l0, 1, %l1
.org 0x200
        done
