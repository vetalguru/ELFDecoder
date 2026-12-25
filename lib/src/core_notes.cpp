#include "core_notes.h"

#include <algorithm>
#include <array>
#include <format>
#include <span>

#include "byte_reader.h"
#include "image.h"

namespace elf
{

namespace
{

constexpr auto x86Registers =
    std::to_array<std::string_view>({"ebx", "ecx", "edx", "esi", "edi", "ebp", "eax", "ds", "es", "fs", "gs",
                                     "orig_eax", "eip", "cs", "eflags", "esp", "ss"});
constexpr auto amd64Registers = std::to_array<std::string_view>(
    {"r15",    "r14", "r13", "r12",     "rbp",     "rbx", "r11",      "r10", "r9",
     "r8",     "rax", "rcx", "rdx",     "rsi",     "rdi", "orig_rax", "rip", "cs",
     "rflags", "rsp", "ss",  "fs_base", "gs_base", "ds",  "es",       "fs",  "gs"});
constexpr auto armRegisters =
    std::to_array<std::string_view>({"r0", "r1", "r2", "r3", "r4", "r5", "r6", "r7", "r8", "r9", "r10", "r11",
                                     "r12", "sp", "lr", "pc", "cpsr", "orig_r0"});
constexpr auto aarch64Registers = std::to_array<std::string_view>(
    {"x0",  "x1",  "x2",  "x3",  "x4",  "x5",  "x6",  "x7",  "x8",  "x9",    "x10", "x11",
     "x12", "x13", "x14", "x15", "x16", "x17", "x18", "x19", "x20", "x21",   "x22", "x23",
     "x24", "x25", "x26", "x27", "x28", "x29", "x30", "sp",  "pc",  "pstate"});
constexpr auto riscVRegisters = std::to_array<std::string_view>(
    {"pc", "ra", "sp", "gp", "tp", "t0", "t1", "t2", "s0", "s1", "a0",  "a1",  "a2", "a3", "a4", "a5",
     "a6", "a7", "s2", "s3", "s4", "s5", "s6", "s7", "s8", "s9", "s10", "s11", "t3", "t4", "t5", "t6"});
constexpr auto loongArchRegisters = std::to_array<std::string_view>(
    {"r0",  "r1",  "r2",  "r3",  "r4",  "r5",  "r6",  "r7",  "r8",      "r9",  "r10", "r11",
     "r12", "r13", "r14", "r15", "r16", "r17", "r18", "r19", "r20",     "r21", "r22", "r23",
     "r24", "r25", "r26", "r27", "r28", "r29", "r30", "r31", "orig_a0", "era", "badv"});
constexpr auto powerRegisters = std::to_array<std::string_view>(
    {"r0",  "r1",      "r2",  "r3",  "r4",  "r5",  "r6",    "r7",   "r8",  "r9",    "r10",
     "r11", "r12",     "r13", "r14", "r15", "r16", "r17",   "r18",  "r19", "r20",   "r21",
     "r22", "r23",     "r24", "r25", "r26", "r27", "r28",   "r29",  "r30", "r31",   "nip",
     "msr", "orig_r3", "ctr", "lr",  "xer", "cr",  "softe", "trap", "dar", "dsisr", "result"});
constexpr auto s390Registers =
    std::to_array<std::string_view>({"pswm", "pswa", "r0", "r1", "r2", "r3", "r4", "r5", "r6", "r7", "r8",
                                     "r9", "r10", "r11", "r12", "r13", "r14", "r15"});
constexpr auto mipsRegisters = std::to_array<std::string_view>(
    {"r0",  "r1",  "r2",  "r3",  "r4",  "r5",  "r6",  "r7",  "r8",  "r9",       "r10",    "r11",  "r12",
     "r13", "r14", "r15", "r16", "r17", "r18", "r19", "r20", "r21", "r22",      "r23",    "r24",  "r25",
     "r26", "r27", "r28", "r29", "r30", "r31", "lo",  "hi",  "epc", "badvaddr", "status", "cause"});

/// Registers as the kernel writes them.
struct RegisterSet
{
    std::uint16_t machine;
    std::span<const std::string_view> names;
    /// Words in front of them that hold nothing, in 32-bit files.
    std::size_t skipped32 = 0;
};

constexpr auto registerSets = std::to_array<RegisterSet>({
    {machine::i386, x86Registers},
    {machine::amd64, amd64Registers},
    {machine::arm, armRegisters},
    {machine::aarch64, aarch64Registers},
    {machine::riscV, riscVRegisters},
    {machine::loongArch, loongArchRegisters},
    {machine::ppc, powerRegisters},
    {machine::ppc64, powerRegisters},
    {machine::s390, s390Registers},
    {machine::mips, mipsRegisters, 6},
});

/// Signals that have the same number on all machines, and those of most machines.
std::string signalName(std::uint32_t signal, std::uint16_t machine)
{
    static constexpr auto common = std::to_array<std::string_view>(
        {"",          "SIGHUP",  "SIGINT",    "SIGQUIT", "SIGILL",   "SIGTRAP", "SIGABRT", "SIGBUS",
         "SIGFPE",    "SIGKILL", "SIGUSR1",   "SIGSEGV", "SIGUSR2",  "SIGPIPE", "SIGALRM", "SIGTERM",
         "SIGSTKFLT", "SIGCHLD", "SIGCONT",   "SIGSTOP", "SIGTSTP",  "SIGTTIN", "SIGTTOU", "SIGURG",
         "SIGXCPU",   "SIGXFSZ", "SIGVTALRM", "SIGPROF", "SIGWINCH", "SIGIO",   "SIGPWR",  "SIGSYS"});
    constexpr std::array otherNumbers{machine::mips, machine::alpha, machine::sparc, machine::sparcV9,
                                      machine::paRisc};
    constexpr std::array<std::uint32_t, 3> differentLow{7, 10, 12};
    const bool other = std::ranges::find(otherNumbers, machine) != otherNumbers.end();
    const bool different = std::ranges::find(differentLow, signal) != differentLow.end() || signal > 15;
    const bool known = signal != 0 && signal < common.size() && !(other && different);
    return known ? std::format("signal {} ({})", signal, common.at(signal))
                 : std::format("signal {}", signal);
}

std::string_view textUpToZero(Bytes data)
{
    const auto end = std::ranges::find(data, std::uint8_t{0});
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): bytes are read as characters
    return {reinterpret_cast<const char*>(data.data()), static_cast<std::size_t>(end - data.begin())};
}

class CoreNoteReader
{
public:
    CoreNoteReader(const Note& note, const FileHeader& header)
        : m_header(header)
        , m_data(note.description)
    {
    }

    /// The state of one thread: struct elf_prstatus of Linux.
    [[nodiscard]] std::optional<CoreNoteText> status() const
    {
        // Structures of m68k are packed closer.
        const std::size_t signalSize = m_header.machine == machine::m68k ? 14 : 16;
        const std::size_t size = signalSize + 2 * wordSize() + 16 + 8 * wordSize();
        if(m_data.size() < size)
        {
            return std::nullopt;
        }
        ByteReader reader = readerFrom(12);
        const std::uint32_t signal = reader.u16();
        reader.take(signalSize - 14);
        const std::uint64_t pending = reader.word();
        const std::uint64_t blocked = reader.word();
        const std::uint32_t process = reader.u32();
        const std::uint32_t parent = reader.u32();
        const std::uint32_t group = reader.u32();
        const std::uint32_t session = reader.u32();
        CoreNoteText text;
        text.summary = std::format("thread {}, {}", process, signalName(signal, m_header.machine));
        text.details.push_back(
            std::format("parent {}, group {}, session {}, pending signals {:#x}, blocked signals {:#x}",
                        parent, group, session, pending, blocked));
        std::string times;
        for(const std::string_view name : {"user time", "system time", "of children", "and"})
        {
            const std::uint64_t seconds = reader.word();
            times += std::format("{}{} {}.{:06}", times.empty() ? "" : ", ", name, seconds, reader.word());
        }
        text.details.push_back(times);
        addRegisters(text, readerFrom(size));
        return text;
    }

    /// The process: struct elf_prpsinfo of Linux.
    [[nodiscard]] std::optional<CoreNoteText> process() const
    {
        const std::size_t start = wordSize();
        constexpr std::size_t nameSize = 16;
        constexpr std::size_t argumentsSize = 80;
        const std::size_t fixedSize = start + wordSize() + 16 + nameSize + argumentsSize;
        // User and group have two bytes on old machines.
        const std::size_t idSize = m_data.size() == fixedSize + 4 ? 2 : 4;
        if(m_data.size() != fixedSize + 2 * idSize)
        {
            return std::nullopt;
        }
        const char state = static_cast<char>(m_data[1]);
        const auto nice = static_cast<std::int8_t>(m_data[3]);
        ByteReader reader = readerFrom(start);
        const std::uint64_t flags = reader.word();
        const std::uint32_t user = idSize == 2 ? reader.u16() : reader.u32();
        const std::uint32_t userGroup = idSize == 2 ? reader.u16() : reader.u32();
        const std::uint32_t process = reader.u32();
        const std::uint32_t parent = reader.u32();
        const std::uint32_t group = reader.u32();
        const std::uint32_t session = reader.u32();
        const std::string_view program = textUpToZero(reader.take(nameSize));
        const std::string_view command = textUpToZero(reader.take(argumentsSize));
        CoreNoteText text;
        text.summary = std::format(R"(process {}, program "{}", command "{}")", process, program, command);
        text.details.push_back(std::format("state {}, nice {}, flags {:#x}, user {}, group {}",
                                           state != '\0' ? std::string(1, state) : "unknown", nice, flags,
                                           user, userGroup));
        text.details.push_back(
            std::format("parent {}, process group {}, session {}", parent, group, session));
        return text;
    }

    /// Why the program was stopped: siginfo_t.
    [[nodiscard]] std::optional<CoreNoteText> signal() const
    {
        const std::size_t start = wordSize() == 8 ? 16 : 12;
        if(m_data.size() < start + 8 + wordSize())
        {
            return std::nullopt;
        }
        ByteReader reader = readerFrom(0);
        const std::uint32_t signal = reader.u32();
        const std::uint32_t second = reader.u32();
        const std::uint32_t third = reader.u32();
        // MIPS has the code in front of the error.
        const bool codeFirst = m_header.machine == machine::mips;
        const auto code = static_cast<std::int32_t>(codeFirst ? second : third);
        const std::uint32_t error = codeFirst ? third : second;
        CoreNoteText text;
        text.summary =
            std::format("{}, code {}, error {}", signalName(signal, m_header.machine), code, error);
        constexpr std::array<std::string_view, 5> withAddress{"SIGILL", "SIGTRAP", "SIGBUS", "SIGFPE",
                                                              "SIGSEGV"};
        const bool hasAddress = std::ranges::any_of(withAddress,
                                                    [&](std::string_view name)
                                                    {
                                                        return text.summary.find(name) != std::string::npos;
                                                    });
        reader = readerFrom(start);
        // The kernel has codes above 0, a signal sent by a program has others.
        if(code > 0 && code < 0x80)
        {
            if(hasAddress)
            {
                text.details.push_back(std::format("address {:#x}", reader.word()));
            }
        }
        else if(code <= 0)
        {
            const std::uint32_t sender = reader.u32();
            text.details.push_back(std::format("sent by process {}, user {}", sender, reader.u32()));
        }
        return text;
    }

    /// What the kernel told the program at its start: pairs of numbers.
    [[nodiscard]] std::optional<CoreNoteText> auxiliaryVector() const
    {
        static constexpr auto names = std::to_array<std::string_view>({"NULL",
                                                                       "IGNORE",
                                                                       "EXECFD",
                                                                       "PHDR",
                                                                       "PHENT",
                                                                       "PHNUM",
                                                                       "PAGESZ",
                                                                       "BASE",
                                                                       "FLAGS",
                                                                       "ENTRY",
                                                                       "NOTELF",
                                                                       "UID",
                                                                       "EUID",
                                                                       "GID",
                                                                       "EGID",
                                                                       "PLATFORM",
                                                                       "HWCAP",
                                                                       "CLKTCK",
                                                                       "FPUCW",
                                                                       "DCACHEBSIZE",
                                                                       "ICACHEBSIZE",
                                                                       "UCACHEBSIZE",
                                                                       "IGNOREPPC",
                                                                       "SECURE",
                                                                       "BASE_PLATFORM",
                                                                       "RANDOM",
                                                                       "HWCAP2",
                                                                       "RSEQ_FEATURE_SIZE",
                                                                       "RSEQ_ALIGN",
                                                                       "HWCAP3",
                                                                       "HWCAP4",
                                                                       "EXECFN",
                                                                       "SYSINFO",
                                                                       "SYSINFO_EHDR",
                                                                       "L1I_CACHESHAPE",
                                                                       "L1D_CACHESHAPE",
                                                                       "L2_CACHESHAPE",
                                                                       "L3_CACHESHAPE",
                                                                       "",
                                                                       "",
                                                                       "L1I_CACHESIZE",
                                                                       "L1I_CACHEGEOMETRY",
                                                                       "L1D_CACHESIZE",
                                                                       "L1D_CACHEGEOMETRY",
                                                                       "L2_CACHESIZE",
                                                                       "L2_CACHEGEOMETRY",
                                                                       "L3_CACHESIZE",
                                                                       "L3_CACHEGEOMETRY",
                                                                       "",
                                                                       "",
                                                                       "",
                                                                       "MINSIGSTKSZ"});
        CoreNoteText text;
        ByteReader reader = readerFrom(0);
        while(reader.remaining() >= 2 * wordSize())
        {
            const std::uint64_t type = reader.word();
            const std::uint64_t value = reader.word();
            const std::string_view name = type < names.size() ? names.at(static_cast<std::size_t>(type)) : "";
            text.details.push_back(
                std::format("{:<18} {:#x}", name.empty() ? std::to_string(type) : std::string(name), value));
        }
        text.summary = std::format("{} entries", text.details.size());
        return text;
    }

    /// The files that were mapped into memory: a number of files, the size of a page, three numbers for each
    /// file, and then the names.
    [[nodiscard]] std::optional<CoreNoteText> files() const
    {
        if(m_data.size() < 2 * wordSize())
        {
            return std::nullopt;
        }
        ByteReader reader = readerFrom(0);
        const std::uint64_t count = reader.word();
        const std::uint64_t pageSize = reader.word();
        const std::uint64_t entrySize = 3 * wordSize();
        if(count > reader.remaining() / entrySize)
        {
            return std::nullopt;
        }
        std::uint64_t name = 2 * wordSize() + count * entrySize;
        CoreNoteText text;
        text.summary = std::format("{} mapped files, offsets in units of {} bytes", count, pageSize);
        for(std::uint64_t i = 0; i < count; ++i)
        {
            const std::uint64_t start = reader.word();
            const std::uint64_t end = reader.word();
            const std::uint64_t offset = reader.word();
            const auto path = name < m_data.size() ? findString(m_data, name) : std::nullopt;
            text.details.push_back(
                std::format("{:#x}-{:#x} {:#x} {}", start, end, offset, path.value_or("<corrupt>")));
            name += path ? path->size() + 1 : m_data.size();
        }
        return text;
    }

private:
    [[nodiscard]] std::size_t wordSize() const { return m_header.fileClass == Class::Elf64 ? 8 : 4; }
    [[nodiscard]] ByteReader readerFrom(std::size_t start, Class fileClass) const
    {
        return {m_data.subspan(start), m_header.byteOrder, fileClass};
    }
    [[nodiscard]] ByteReader readerFrom(std::size_t start) const
    {
        return readerFrom(start, m_header.fileClass);
    }

    void addRegisters(CoreNoteText& text, ByteReader reader) const
    {
        const auto* const set = std::ranges::find(registerSets, m_header.machine, &RegisterSet::machine);
        // Programs with 32-bit addresses for a 64-bit processor still have whole registers.
        constexpr std::uint32_t mipsAbi2 = 0x20;
        const bool wide = m_header.fileClass == Class::Elf64 || m_header.machine == machine::amd64 ||
                          (m_header.machine == machine::mips && (m_header.flags & mipsAbi2) != 0);
        const std::size_t size = wide ? 8 : 4;
        if(set == registerSets.end() ||
           reader.remaining() < size * (set->names.size() + (wide ? 0 : set->skipped32)))
        {
            return;
        }
        reader.take(wide ? 0 : size * set->skipped32);
        constexpr std::size_t inLine = 4;
        std::string line;
        for(std::size_t i = 0; i < set->names.size(); ++i)
        {
            const std::uint64_t value = wide ? reader.u64() : reader.u32();
            line += std::format("{:<8} {:0{}x}", set->names[i], value, 2 * size);
            const bool last = i + 1 == set->names.size() || i % inLine == inLine - 1;
            line += last ? "" : "  ";
            if(last)
            {
                text.details.push_back(line);
                line.clear();
            }
        }
    }

    const FileHeader& m_header;
    Bytes m_data;
};

} // namespace

std::optional<CoreNoteText> coreNoteText(const Note& note, const FileHeader& header)
{
    if(note.owner != "CORE")
    {
        return std::nullopt;
    }
    const CoreNoteReader reader(note, header);
    switch(note.type)
    {
    case 1:
        return reader.status();
    case 3:
        return reader.process();
    case 6:
        return reader.auxiliaryVector();
    case 0x46494c45:
        return reader.files();
    case 0x53494749:
        return reader.signal();
    default:
        return std::nullopt;
    }
}

} // namespace elf
