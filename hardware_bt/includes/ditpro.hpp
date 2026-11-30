#pragma once
// DitPro / dits kernel driver backend.
//
// Transport and structure layouts are taken verbatim from the uapi.h +
// main.cpp reference the operator supplied -- nothing here is guessed.
// Two flavours share one ABI: "ditpro" is reached by syscall(18, cmd,
// arg) and "dits" by ioctl(fd, cmd, arg). Discovery always goes through
// the syscall (VERSION then LINK); bit 63 of the returned version word
// says which flavour is live, the low 32 bits are the version number.
//
// Every command id is MAGIC + enum value, and every call returns 0 on
// success (the reference notes the array-object read as the one
// exception, which this backend does not use).
//
// Hardware breakpoints here are PER-TID, exactly like the TWT backend:
// install on each thread of the target, query that thread for the
// captured register snapshot, and override its float registers to
// rewrite values at the trap site. HWBP_OVERRIDE with fp_mask==0 is how
// an edit is withdrawn again.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <string>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <vector>

namespace ditpro {

inline constexpr long kSyscallNr = 18;
inline constexpr std::uint32_t kMagic = 0x61618u;
inline constexpr unsigned kGprCount = 31;   // SH_GPR_COUNT
inline constexpr unsigned kFpVregs  = 32;   // SH_FP_VREGS
inline constexpr std::uint32_t kTypeWrite = 2u;       // HWBP_TYPE_W
inline constexpr std::uint32_t kTypeExec = 4u;        // HWBP_TYPE_X
inline constexpr std::uint32_t kFlagCaptureFp = 1u << 9; // HWBP_FLAG_CAPTURE_FP
inline constexpr std::uint64_t kFlagNoCache = 1ULL << 1; // MEM_FLAG_NOCACHE

enum class Cmd : std::uint32_t {
    LINK           = 0x10,
    VERSION        = 0x11,
    MEM_READ       = 0x100,
    MEM_WRITE      = 0x200,
    PROC_PID       = 0x300,
    PROC_MODULE    = 0x400,
    HWBP_INSTALL   = 0x2001,
    HWBP_UNINSTALL = 0x2002,
    HWBP_ENABLE    = 0x2003,
    HWBP_DISABLE   = 0x2004,
    HWBP_QUERY     = 0x2005,
    HWBP_OVERRIDE  = 0x2006,
};
inline constexpr std::uint32_t kcmd(Cmd cmd){return kMagic + static_cast<std::uint32_t>(cmd);}

struct AccessModule {
    int pid;
    const char* name;
    std::uintptr_t addr_start; // doubles as the "bss" input flag, as in the reference
    std::uintptr_t addr_end;
};
struct AccessPvm {
    int pid;
    std::uintptr_t addr;
    void* buffer;
    std::size_t size;
    std::uint64_t flags;
};
struct FpRegs {
    std::uintptr_t lo[kFpVregs];
    std::uintptr_t hi[kFpVregs];
    std::uint32_t fpsr;
    std::uint32_t fpcr;
};
struct HwbpRequest {
    std::uintptr_t address;
    std::uint32_t tid;
    std::uint32_t flags;
    std::uint32_t bp_type;
    std::uint32_t bp_len;
};
struct HwbpQuery {
    std::uintptr_t address;
    std::uint32_t tid;
    std::uint32_t hit_count;
    std::uint32_t is_disabled;
    std::uint32_t fp_valid;
    std::uint64_t regs[kGprCount];
    std::uintptr_t sp;
    std::uintptr_t pc;
    std::uintptr_t pstate;
    FpRegs fp;
};
struct HwbpOverride {
    std::uintptr_t address;
    std::uint32_t tid;
    std::uint32_t reg_mask;
    std::uint64_t regs[kGprCount];
    std::uint32_t fp_mask;
    std::uint32_t fp_control_mask;
    FpRegs fp;
};

class Driver {
    int fd_ = -1;
    bool ioctl_mode_ = false; // false = ditpro (syscall), true = dits (ioctl)
    bool ready_ = false;
    std::uint32_t version_ = 0;

public:
    // Both flavours accept the same command ids; only the transport differs.
    long call(std::uint32_t cmd) {
        if(ioctl_mode_)return fd_<0?-1: ::ioctl(fd_,cmd);
        return ::syscall(kSyscallNr,cmd);
    }
    long call(std::uint32_t cmd,const void* arg) {
        if(ioctl_mode_)return fd_<0?-1: ::ioctl(fd_,cmd,arg);
        return ::syscall(kSyscallNr,cmd,arg);
    }
    long call(std::uint32_t cmd,long arg) {
        if(ioctl_mode_)return fd_<0?-1: ::ioctl(fd_,cmd,arg);
        return ::syscall(kSyscallNr,cmd,arg);
    }

    bool connect() {
        unsigned long version = 0;
        errno = 0;
        if(::syscall(kSyscallNr,kcmd(Cmd::VERSION),&version)!=0)return false;
        ioctl_mode_ = ((version >> 63UL) & 1UL) != 0;
        const long fd = ::syscall(kSyscallNr,kcmd(Cmd::LINK));
        fd_ = static_cast<int>(fd);
        version_ = static_cast<std::uint32_t>(version);
        // LINK also ties the handle to this process so the kernel side
        // releases on exit. dits needs the fd; ditpro does not.
        ready_ = !ioctl_mode_ || fd_ >= 0;
        return ready_;
    }
    bool ready() const {return ready_;}
    bool is_dits() const {return ioctl_mode_;}
    std::uint32_t version() const {return version_;}
    const char* flavour() const {return ioctl_mode_?"dits":"ditpro";}

    bool read(int pid,std::uintptr_t address,void* buffer,std::size_t size) {
        if(!ready_||pid<=0||!address||!buffer||!size)return false;
        AccessPvm cm{pid,address,buffer,size,kFlagNoCache};
        return call(kcmd(Cmd::MEM_READ),&cm)==0;
    }
    bool write(int pid,std::uintptr_t address,const void* buffer,std::size_t size) {
        if(!ready_||pid<=0||!address||!buffer||!size)return false;
        AccessPvm cm{pid,address,const_cast<void*>(buffer),size,0};
        return call(kcmd(Cmd::MEM_WRITE),&cm)==0;
    }
    int find_pid(const char* name) {
        if(!ready_||!name)return -1;
        const long result=call(kcmd(Cmd::PROC_PID),static_cast<const void*>(name));
        return result>2?static_cast<int>(result):-1;
    }
    // Returns 0 when the module is not present; start/end are the mapped range.
    std::uintptr_t module_base(int pid,const char* name,std::uintptr_t* end=nullptr) {
        if(!ready_||pid<=0||!name)return 0;
        AccessModule cm{pid,name,0,0};
        if(call(kcmd(Cmd::PROC_MODULE),&cm)!=0)return 0;
        if(end)*end=cm.addr_end;
        return cm.addr_start;
    }

    bool bp_install(int tid,std::uintptr_t address) {
        if(!ready_||tid<=0||!address)return false;
        HwbpRequest request{address,static_cast<std::uint32_t>(tid),kFlagCaptureFp,kTypeExec,4};
        return call(kcmd(Cmd::HWBP_INSTALL),&request)==0;
    }
    // Data watchpoint variant: caller picks the type (kTypeWrite) and the
    // watched length. No CAPTURE_FP -- a watchpoint that only overrides
    // general-purpose registers has no use for the float snapshot.
    bool bp_install_typed(int tid,std::uintptr_t address,std::uint32_t type,std::uint32_t length) {
        if(!ready_||tid<=0||!address)return false;
        HwbpRequest request{address,static_cast<std::uint32_t>(tid),0,type,length};
        return call(kcmd(Cmd::HWBP_INSTALL),&request)==0;
    }
    bool bp_remove(int tid,std::uintptr_t address) {
        if(!ready_||tid<=0||!address)return false;
        HwbpRequest request{address,static_cast<std::uint32_t>(tid),0,0,0};
        return call(kcmd(Cmd::HWBP_UNINSTALL),&request)==0;
    }
    // Re-arms a point that stopped reporting after a hit.
    bool bp_enable(int tid,std::uintptr_t address) {
        if(!ready_||tid<=0||!address)return false;
        HwbpRequest request{address,static_cast<std::uint32_t>(tid),0,0,0};
        return call(kcmd(Cmd::HWBP_ENABLE),&request)==0;
    }
    bool bp_query(int tid,std::uintptr_t address,HwbpQuery& out) {
        if(!ready_||tid<=0||!address)return false;
        std::memset(&out,0,sizeof(out));
        out.address=address;out.tid=static_cast<std::uint32_t>(tid);
        return call(kcmd(Cmd::HWBP_QUERY),&out)==0;
    }
    // values are raw 32-bit float bit patterns, one per set bit in fp_mask,
    // written to the low half of the matching V register (SetFpReg in the
    // reference). fp_mask==0 withdraws this thread's edit entirely.
    bool bp_override_fp(int tid,std::uintptr_t address,std::uint32_t fp_mask,
                        const std::uint32_t* values,unsigned value_count) {
        if(!ready_||tid<=0||!address)return false;
        HwbpOverride request{};
        request.address=address;request.tid=static_cast<std::uint32_t>(tid);
        request.fp_mask=fp_mask;
        unsigned taken=0;
        for(unsigned reg=0;reg<kFpVregs&&taken<value_count;++reg){
            if(!(fp_mask&(1u<<reg)))continue;
            request.fp.lo[reg]=static_cast<std::uintptr_t>(values[taken++]);
        }
        return call(kcmd(Cmd::HWBP_OVERRIDE),&request)==0;
    }

    // General-purpose register override: reg_mask selects which of
    // regs[0..30] the kernel replaces at the trap. reg_mask==0 withdraws
    // this thread's edit, same as the FP variant above.
    bool bp_override_gp(int tid,std::uintptr_t address,std::uint32_t reg_mask,
                        const std::uint64_t* values,unsigned value_count) {
        if(!ready_||tid<=0||!address)return false;
        HwbpOverride request{};
        request.address=address;request.tid=static_cast<std::uint32_t>(tid);
        request.reg_mask=reg_mask;
        unsigned taken=0;
        for(unsigned reg=0;reg<kGprCount&&taken<value_count;++reg){
            if(!(reg_mask&(1u<<reg)))continue;
            request.regs[reg]=values[taken++];
        }
        return call(kcmd(Cmd::HWBP_OVERRIDE),&request)==0;
    }

    static std::vector<int> all_tids(int pid) {
        std::vector<int> tids;
        if(pid<=0)return tids;
        const std::string path="/proc/"+std::to_string(pid)+"/task";
        DIR* dir=::opendir(path.c_str());
        if(!dir)return tids;
        while(dirent* entry=::readdir(dir)){
            if(entry->d_name[0]=='.')continue;
            const int tid=std::atoi(entry->d_name);
            if(tid>0)tids.push_back(tid);
        }
        ::closedir(dir);
        return tids;
    }
};

} // namespace ditpro
