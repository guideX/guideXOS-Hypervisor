# guideXOS Hypervisor AMD64-3 control flow and stack qualification

## Outcome and revisions

**`AMD64_CONTROL_FLOW_AND_STACK_ACCEPTED`**. All AMD64-3 gates passed. The authenticated unrelated shared failures remain as documented below.

The starting revision was `ff86bc00ab31804b87e43d8722beddc9e2f786b4` on `AMD64`, with a clean worktree. The implementation and tests are in `c1fa9024cdbf3a992aa8054b5b213217c70e32bf`. The subsequent closure commit contains this report and `.phase-amd64`. The shared `.phase` and other architecture markers remain unchanged.

## Execution profile

The existing explicitly initialized 64-bit context uses sixteen 64-bit GPRs, RIP and RFLAGS with flat linear addresses. Stack operands are eight bytes and RSP grows downward. Stack memory uses the existing checked ordinary-RAM interface, with little-endian transfers and unaligned access permitted. The whole range must be canonical under the 48-bit rule, fit without unsigned address overflow, and satisfy mapping and permission checks on every page.

Relative displacements are sign-extended and added to the address after the complete instruction using modulo-2^64 arithmetic. A taken target must be canonical. An untaken conditional branch advances sequentially. A valid transfer retires before the next fetch, even when the destination is unmapped or undecodable. Fetch remains bounded to 15 bytes and uses the existing read-access contract.

This profile excludes reset, long-mode activation, full segmentation, privilege transitions, architectural exception delivery, execute-only fetch permissions, paging implementation, MMIO transaction guarantees, CET and shadow stacks.

## Supported encodings

| Form | Encoding and behavior |
|---|---|
| PUSH register | `50+rd`, 64-bit register, REX.B extends to R8–R15 |
| PUSH immediate | `6A ib` or `68 id`, sign-extended to 64 bits |
| PUSH register or memory | `FF /6`, 64-bit operand |
| POP register | `58+rd`, REX.B extends to R8–R15 |
| POP register or memory | `8F /0`, 64-bit operand |
| JMP relative | `EB cb` or `E9 cd` |
| JMP indirect | `FF /4`, 64-bit register or memory |
| Jcc | `70+cc cb` or `0F 80+cc cd`, all 16 condition codes |
| CALL relative | `E8 cd`, near rel32 |
| CALL indirect | `FF /2`, 64-bit register or memory |
| RET | `C3` or `C2 iw`, unsigned 16-bit stack adjustment |

REX.B and REX.X extend applicable register and address fields. REX.R does not extend the opcode group selector. REX.W is accepted for these default-64-bit forms. The existing decoder uses the last effective REX prefix. Operand-size override `66` is explicitly rejected for stack and control forms. Address-size overrides, segment overrides, LOCK and REP prefixes remain unsupported. Far transfers, other group selectors and unsupported two-byte opcodes stop explicitly.

ModR/M, SIB, displacement and RIP-relative decoding reuse the AMD64-2 implementation. RIP-relative operands use the complete instruction end. The original scalar encodings and register aliases remain qualified.

## Stack and control semantics

PUSH reads its source using entry registers, then stores at RSP minus eight. PUSH RSP stores the original RSP. PUSH memory uses the original RSP for address generation.

POP reads the original top of stack, then computes the incremented RSP. POP RSP replaces that increment with the popped value. A memory destination based on RSP uses the incremented value for its effective address.

CALL resolves its target using entry state, validates the target, stores the complete next RIP at RSP minus eight and transfers control. This ordering also handles CALL RSP and a target stored at the location about to receive the return address. RET reads and validates the stored target, then advances RSP by eight plus the unsigned immediate when present.

The condition evaluator uses CF, PF, ZF, SF and OF. The even condition selectors test OF, CF, ZF, CF or ZF, SF, PF, SF differing from OF, and ZF or SF differing from OF. Odd selectors invert the corresponding result. Stack and control instructions preserve RFLAGS.

Register changes are staged until the checked memory operation succeeds. Rejected instructions preserve RIP, RSP, other GPRs, RFLAGS and ordinary RAM. The shared RAM implementation validates page spans before writing. Device or hook side effects are outside the ordinary-RAM guarantee. A failed target read, noncanonical target, stack access failure and subsequent instruction-fetch failure are distinct stops. Diagnostics include the instruction address and disassembly, length, stack pointer and retirement outcome, with target or branch direction on successful transfers.

## References

- [AMD64 APM Volume 3](https://docs.amd.com/v/u/en-US/24594_3.37), revision 3.37, July 2025. Sections 1.4–1.6 and 2.2 cover instruction and operand encoding. The CALL (Near), JMP (Near), Jcc, PUSH, POP and RET (Near) instruction entries define the selected forms.
- [AMD64 APM Volume 1](https://www.amd.com/content/dam/amd/en/documents/processor-tech-docs/programmer-references/24592.pdf), revision 3.23, October 2020, provides the application programming and control-transfer context.
- [Intel SDM combined volumes](https://cdrdv2-public.intel.com/874240/325462-090-sdm-vol-1-2abcd-3abcd-4.pdf), revision 090, Volume 2 instruction entries CALL, JMP, Jcc, PUSH, POP and RET, and the instruction-format chapter. The POP entry specifies the updated stack pointer for a stack-based memory destination.

## Independent evidence

NASM 2.16.03 assembled the checked-in sources. GNU objdump 2.46.0.20260210 independently disassembled the binaries. The [encoding verifier](../../tools/verify_amd64_phase3_encodings.py) checks byte identity, instruction boundaries and mnemonics for 112 instructions, including both Jcc widths and all registers. The VM decoder checks the same manifest. Run `python tools/verify_amd64_phase3_encodings.py` to reproduce it.

The [encoding listing](AMD64_PHASE3_ENCODING_DISASSEMBLY.txt) and [workload listing](AMD64_PHASE3_WORKLOAD_DISASSEMBLY.txt) record instruction boundaries. The native Win64 wrapper uses a dedicated stack, saves and restores host nonvolatile registers and captures registers and flags. Native execution is limited to controlled valid fixtures. Guest code, data and stack addresses are normalized for comparison. Native processor identity was Intel Core i5-10500, GenuineIntel, processor ID `BFEBFBFF000A0653`. QEMU was unavailable.

| Fixture source and checked binary | SHA-256 |
|---|---|
| `amd64_phase3_array` | `4C7386F9EDF7C6444AEB0A3A42CBF5A302755F4B0A982CC521026F5418143611` |
| `amd64_phase3_nested` | `8F0E70FA33A1E5E6D5F3F1D21741DB4F2EE180E681AEDD0EAE9DE56090C7963C` |
| `amd64_phase3_recursive` | `B1EB7637DAFFCF06C31F85E2990E36FF75636A77C572661DF740D121925B8290` |
| `amd64_phase3_alias` | `810622078697B9D461717E958F310975FD15B29F4D5F8FF41A8A3BB8D20C44DC` |
| `amd64_phase3_encodings` | `228A290A57F99F5CAF4C0ACCBFFFB078FB2B67B29B5B86770E715E6FCC9BE650` |

Sources and binaries are in `tests/fixtures`. The native wrapper is `amd64_phase3_wrapper.asm`. Fresh NASM output is checked against the stored binaries during qualification.

## Production workloads and continuation

| Workload | Result | Retired | Evidence |
|---|---:|---:|---|
| Array | 5050 | 509 | 100 iterations over integers 1–100, input and sentinel preservation, final pointer and counter checked |
| Nested | 42 | 29 | Two calls, three active frames including entry, direct and register-indirect calls, stack locals and preserved registers |
| Recursion | 55 | 103 | Eleven calls including the base case, maximum depth 12 including entry, verified return order |
| RSP aliases | 6 and 6 in output | 26 | PUSH RSP, POP RSP, memory operands based on RSP and memory-indirect CALL |

Every workload runs through the production VM with a 5,000-instruction budget. The fixture convention passes the output pointer in RDI, uses registers for arguments and reserves a caller return address on the dedicated stack. Entry-frame RSP and final caller RSP are checked. Native and guest GPRs, defined status flags, stack bytes and output memory agree after address normalization. Final compared status flags were `0x44` for each workload. Full register and call/return traces are printed by `test_amd64`.

Separate initialized VMs restore memory-backed snapshots immediately before the first CALL, after the nested CALL, before the nested RET, inside the array loop and at an active recursive depth. Each continuation matches uninterrupted execution in full RAM, serialized AMD64 state and diagnostics, instruction count and cycle count. Active stack bytes and return addresses are part of the memory comparison.

## Acceptance matrix

| Gate | Result | Evidence |
|---|---|---|
| A | PASS | Eight AMD64-1 groups, 311 checks and 7,834 AMD64-2 address cases per configuration |
| B | PASS | All GPRs, immediate sign extension, stack memory and RSP aliases |
| C | PASS | Relative displacement limits, indirect registers and memory, target validation |
| D | PASS | 2,048 condition, flag, width and direction cases plus arithmetic-generated flags |
| E | PASS | Direct and indirect CALL, RET and unsigned imm16 adjustment |
| F | PASS | Cross-page, denied, unmapped, noncanonical and overflowing ranges preserve state on rejection |
| G | PASS | 112 independently disassembled encodings, truncation, unsupported groups and prefixes, length limits |
| H | PASS | Four controlled native workload comparisons |
| I | PASS | Array result and 509 retirements |
| J | PASS | Nested result and 29 retirements |
| K | PASS | Bounded recursion and 103 retirements |
| L | PASS | Five memory-backed continuation checkpoints |
| M | PASS with authenticated baseline exceptions | Debug and optimized Release, full CTest and isolated ISA selection |
| N | PASS | Report, phase marker and repository closure |

## Regression results

Debug used `-g` and Release used `-O3` without `NDEBUG`. CMake 4.3.1, Ninja and MinGW-w64 GNU C++ 15.2.0 built the targets. Python was 3.12.10.

Both configurations passed the eight foundation groups with 311 active checks, 7,834 address cases, the original native fixtures and the memory-backed continuation tests. The AMD64-1 binary retains SHA-256 `53A88C9B6C53DB0443D42FAD4835CC133127D8ADE9EA096A8ACEFE1E155689D4`. The AMD64-2 binary retains SHA-256 `5138EE313B5145327C75005D885106D2EDBA267DE5C2AD07DC427710A14E60ED` and executes 31 instructions.

Full CTest passed 11 of 13 in each configuration. SyscallTests failed at `dispatcher.IsSyscallInstruction(syscallBreak)`, line 81. DebuggerTests failed at `controlFlow.currentSlot == 1`, line 40. Both failures and exit code 3 were reproduced in both configurations from the authenticated `93eed2369b295eb8b67dd654e667f16be11573de` baseline. The ordinary ISA executable also exited 3 at the previously authenticated IA-64 NaT serialization assertion, line 1551.

The isolated selector ran 92 functions per configuration. Each produced 83 passes and nine failures. All nine exit codes and assertion expressions and line numbers matched the archived baseline after normalizing source paths. They cover the IA-64 variable shift, EFI allocation, EFI thunk, two HandleProtocol cases, nonlocal return, OpenVolume and two out-of-bounds cases. Direct CPU execution and RISC-V fetch/decode tests passed in both configurations. No assertions were changed to suppress failures.

The [build-local relinker](../../tools/relink_amd64_ctest_local.py) remains necessary for existing MinGW link omissions in the syscall, debugger, profiler, fuzzer and ELF validation targets. Build the CTest targets with Ninja using `-k 0` so all required objects are produced, then run the relinker for each build directory. It adds the socket library and uses the AMD64 test target's production objects for ELF validation. The [selector tool](../../tools/qualify_amd64_shared_isa.py) generates an isolated entry point from the unchanged test functions. Link it with the corresponding ISA target objects, replacing the original test object, and run each function separately.

## Limits and next phase

The in-memory VM snapshot path is qualified. The separate IA-64-specific full-machine checkpoint codec remains outside this profile. Architectural fault delivery, MMIO atomicity, additional operand sizes, far transfers, operating-system boot and ABI completeness remain outside scope.

`.phase-amd64` preserves AMD64-1 and AMD64-2 completion, records AMD64-3 complete and identifies AMD64-4 as next. A proposed AMD64-4 scope is immediate integer arithmetic and comparison forms, with independent encoding, flag and memory-failure qualification.


## Repository synchronization

The configured remote remains `git@github.com:guideX/guideXOS-Hypervisor.git`. A process-local TortoiseGitPlink configuration completed the fetch and confirmed the remote `AMD64` tip at the starting revision. No credentials, global SSH settings or remote URLs were changed. The closure commit contains this report and the AMD64 marker. Its push and remote identity are verified in the closure response.
