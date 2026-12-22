int bicWorkload(bool print) {
    const auto code = fixture("bic_qualification");
    if (code.size() != 48) return 1;
    ia64::VirtualMachine vm(4096, 1, "ARM32");
    if (!vm.init()) return 1;
    auto* p = plugin(vm);
    if (!p) return 1;
    vm.getMemory().loadBuffer(0, code);
    auto& s = static_cast<State&>(p->getState());
    for (size_t i=0; i<=code.size()/4; ++i) {
        if (print) trace(s, i);
        if (i<code.size()/4 && !vm.step()) return 1;
    }
    return s.readRegister(0)==0xfb && s.readRegister(2)==0 &&
           s.readRegister(7)==0x5a && s.getPC()==48 ? 0 : 1;
}

int traceArm32Bic() { return bicWorkload(true); }

// Focused BIC and snapshot qualification for the bounded A32 profile.
void qualifyBic() {
    check(bicWorkload(false)==0, "independently assembled BIC workload completes");
    ia64::Memory mem(1024, false);
    ia64::ARM32ISAPlugin p;
    auto& s = static_cast<State&>(p.getState());
    auto run = [&](uint32_t instruction) {
        word(mem, 0x100, instruction);
        s.setPC(0x100);
        return p.step(mem);
    };
    // E3C00002 is the instruction that blocked the Release workload.
    s.writeRegister(0, 0x00c5007a);
    check(run(0xe3c00002) == Result::CONTINUE && s.readRegister(0) == 0x00c50078 &&
          s.getPC() == 0x104, "BIC r0,r0,#2 clears alignment bit");
    s.setCPSR(0x300001d3); // C and V set
    s.writeRegister(1, 0xffffffff);
    check(run(0xe3d102ff) == Result::CONTINUE && s.readRegister(0) == 0x0ffffff0 &&
          (s.getCPSR() & 0xf0000000) == 0x30000000,
          "BICS rotated immediate uses shifter carry and preserves V");
    s.setCPSR(0x300001d3);
    s.writeRegister(2, 0x80000000);
    s.writeRegister(3, 0x00000001);
    check(run(0xe1d22003) == Result::CONTINUE && s.readRegister(2) == 0x80000000 &&
          (s.getCPSR() & 0xf0000000) == 0xb0000000,
          "BICS register alias sets N and preserves C and V");
    s.writeRegister(2, 0x12345678);
    check(run(0xe1c22002) == Result::CONTINUE && s.readRegister(2) == 0,
          "BIC with all operands aliased uses original values");
    s.setCPSR(0x400001d3);
    s.writeRegister(0, 0x1234);
    check(run(0x13d00004) == Result::CONTINUE && s.readRegister(0) == 0x1234 &&
          s.getCPSR() == 0x400001d3 && s.getPC() == 0x104,
          "failed BIC condition preserves destination and flags");
    check(run(0x03c00004) == Result::CONTINUE && s.readRegister(0) == 0x1230,
          "successful conditional BIC");
    for (uint32_t invalid : {0xe3c0f002U, 0xe1c00081U, 0xe3e00002U, 0xe3cf0002U, 0xe1c0000fU}) {
        s.setPC(0x100);
        const auto before = p.serialize_state();
        check(run(invalid) == Result::EXCEPTION && p.serialize_state() == before,
              "unsupported neighboring or PC destination encoding is atomic");
    }
}

void qualifyMemorySnapshots() {
    ia64::ARM32ISAPlugin p;
    auto& s = static_cast<State&>(p.getState());
    s.writeSCTLR(State::kSctlrA | State::kSctlrV);
    s.writeVBAR(0x2000);
    s.writeDFSR(0x801); s.writeDFAR(0x1235); s.writeIFSR(8); s.writeIFAR(0x4000);
    const auto v4 = p.serialize_state();
    ia64::ARM32ISAPlugin copy;
    check(copy.deserialize_state(v4) && copy.serialize_state() == v4,
          "modified v4 fault and control state round trips");
    for (size_t n = 0; n < v4.size(); ++n) {
        const std::vector<uint8_t> truncated(v4.begin(), v4.begin() + n);
        check(!copy.deserialize_state(truncated) && copy.serialize_state() == v4,
              "truncated v4 restore is transactional");
    }
    auto bad = v4; bad[165] |= 0x80;
    check(!copy.deserialize_state(bad) && copy.serialize_state() == v4,
          "invalid fault status restore is transactional");
    for (unsigned version : {1U, 2U, 3U}) {
        std::vector<uint8_t> old;
        if (version == 1) {
            old.assign(76, 0); old[0]='G'; old[1]='X'; old[2]='A'; old[3]='R';
            old[72]=0xd3; old[73]=1;
        } else {
            old = v4; old.resize(version == 2 ? 156 : 164);
        }
        old[4]=uint8_t(version); old[6]=uint8_t(old.size()-8);
        if (version == 3) old[156] &= uint8_t(~State::kSctlrA);
        const bool restored = copy.deserialize_state(old);
        auto& migrated = static_cast<State&>(copy.getState());
        check(restored && migrated.getDFSR()==0 && migrated.getDFAR()==0 &&
              migrated.getIFSR()==0 && migrated.getIFAR()==0 && !migrated.alignmentCheck() &&
              migrated.getVBAR()==(version==3 ? 0x2000U : 0U),
              "historical snapshot migrates with deterministic fault defaults");
    }
}

class RejectingRAM final : public ia64::IMemoryMappedDevice {
public:
    uint64_t GetBaseAddress() const override { return 0x300; }
    size_t GetSize() const override { return 4; }
    bool AllowsARM32AtomicWrite() const override { return true; }
    bool Read(uint64_t, uint8_t*, size_t) const override { return false; }
    bool Write(uint64_t, const uint8_t*, size_t) override { return false; }
};

void qualifyTransfers() {
    FaultMemory mem;
    ia64::ARM32ISAPlugin p;
    auto& s = static_cast<State&>(p.getState());
    auto run = [&](uint32_t instruction) {
        word(mem, 0x100, instruction);
        s.setPC(0x100);
        return p.step(mem);
    };
    auto read = [&](uint32_t address, size_t count) {
        uint8_t bytes[4]{};
        mem.Read(address, bytes, count);
        uint32_t value=0;
        for (size_t i=0; i<count; ++i) value |= uint32_t(bytes[i]) << (8*i);
        return value;
    };
    s.writeRegister(0, 0x89abcdef); s.writeRegister(1, 0x200);
    check(run(0xe5a10004)==Result::CONTINUE && s.readRegister(1)==0x204 &&
          read(0x204,4)==0x89abcdef, "pre-index word store and writeback");
    s.writeRegister(0, 0);
    check(run(0xe4110004)==Result::CONTINUE && s.readRegister(0)==0x89abcdef &&
          s.readRegister(1)==0x200, "post-index subtract word load");
    s.writeRegister(0, 0x12345678);
    check(run(0xe5c10001)==Result::CONTINUE && read(0x201,1)==0x78,
          "byte store truncates without alignment restriction");
    check(run(0xe5d12001)==Result::CONTINUE && s.readRegister(2)==0x78,
          "byte load zero extends");
    check(run(0xe1c100b2)==Result::CONTINUE && read(0x202,2)==0x5678,
          "halfword immediate store");
    check(run(0xe1d130b2)==Result::CONTINUE && s.readRegister(3)==0x5678,
          "halfword immediate load zero extends");
    s.writeRegister(2, 8);
    check(run(0xe7810002)==Result::CONTINUE && read(0x208,4)==0x12345678,
          "unshifted register offset store");
    word(mem,0x108,0x10203040);
    check(run(0xe59f0000)==Result::CONTINUE && s.readRegister(0)==0x10203040,
          "PC relative load uses instruction address plus eight");
    word(mem,0x220,0x44332211); word(mem,0x224,0x88776655);
    s.writeRegister(1,0x221);
    check(run(0xe5910000)==Result::CONTINUE && s.readRegister(0)==0x55443322,
          "normal backing supports unaligned word with A clear");
    check(run(0xe1d100b0)==Result::CONTINUE && s.readRegister(0)==0x3322,
          "normal backing supports unaligned halfword with A clear");
    s.writeSCTLR(State::kSctlrA);
    s.writeVBAR(0x400);
    s.writeRegister(1, 0x201);
    const uint32_t cpsr=s.getCPSR();
    check(run(0xe5a10000)==Result::CONTINUE && s.getPC()==0x410 &&
          s.getSPSR()==cpsr && s.readRegister(14)==0x108 &&
          s.readRegister(1)==0x201 && s.getDFSR()==0x801 && s.getDFAR()==0x201,
          "relocated alignment abort preserves base and records write");
    const uint32_t abortCpsr=s.getCPSR();
    word(mem,0x410,0xe5910000);
    check(p.step(mem)==Result::CONTINUE && s.getPC()==0x410 &&
          s.getSPSR()==abortCpsr && s.readRegister(14)==0x418 &&
          s.getDFSR()==1, "nested abort overwrites the active ABT bank");
    ia64::ARM32ISAPlugin restored;
    check(restored.deserialize_state(p.serialize_state()), "restore nested abort state");
    word(mem,0x410,0xe25ef008);
    check(p.step(mem)==Result::CONTINUE && restored.step(mem)==Result::CONTINUE &&
          s.getPC()==0x410 && s.getCPSR()==abortCpsr &&
          p.serialize_state()==restored.serialize_state(), "nested abort snapshot resumes identically");
    s.writeSCTLR(State::kSctlrV | State::kSctlrA);
    s.setPC(0x100);
    check(run(0xe5910000)==Result::CONTINUE && s.getPC()==0xffff0010,
          "high vectors override relocated base for aborts");
    s.reset(); s.writeRegister(1,8190); s.writeRegister(0,0x11223344);
    const uint32_t tail=read(8190,2);
    s.setPC(0x100);
    const auto before=p.serialize_state();
    check(run(0xe5a10000)==Result::EXCEPTION && p.serialize_state()==before &&
          read(8190,2)==tail, "rejected backing write leaves memory and registers intact");
    s.reset(); s.writeRegister(1,0xffc); s.writeRegister(0,0x11223344);
    mem.external=true;
    check(run(0xe5a10004)==Result::CONTINUE && s.getDFSR()==0x808 &&
          s.getDFAR()==0x1000 && s.readRegister(1)==0xffc,
          "external store abort suppresses writeback");
    mem.external=false;
    check(read(0x1000,4)==0, "external store abort leaves backing memory unchanged");
    word(mem,0x300,0xaabbccdd);
    RejectingRAM device; mem.RegisterDevice(&device);
    s.reset(); s.setPC(0x100); s.writeRegister(0,0x11223344); s.writeRegister(1,0x300);
    const auto rejected=p.serialize_state();
    check(run(0xe5810000)==Result::EXCEPTION && p.serialize_state()==rejected,
          "rejected device write stops without architectural changes");
    check(run(0xe5910000)==Result::EXCEPTION && p.serialize_state()==rejected,
          "rejected device read does not fall through to RAM");
    mem.UnregisterDevice(&device);
    check(read(0x300,4)==0xaabbccdd, "rejected device write leaves underlying RAM intact");
}
