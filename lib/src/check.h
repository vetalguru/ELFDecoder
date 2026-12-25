#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "elfcheck.h"
#include "image.h"

namespace elf
{

/// Collects the problems in one chapter of the standard: one entry for each kind.
class Report
{
public:
    Report(std::vector<Violation>& violations, std::string_view chapter)
        : m_violations(violations)
        , m_chapter(chapter)
    {
    }

    /// Notes a problem unless `good` is true. The place is made only if it is needed: `place` returns its
    /// text.
    template <typename Place>
    void require(bool good, std::string_view problem, Place place)
    {
        if(good)
        {
            return;
        }
        for(Violation& violation : m_violations)
        {
            if(violation.chapter == m_chapter && violation.problem == problem)
            {
                ++violation.count;
                return;
            }
        }
        m_violations.push_back({.chapter = m_chapter, .problem = problem, .place = place(), .count = 1});
    }

    /// The same for a problem of the whole file.
    void require(bool good, std::string_view problem)
    {
        require(good, problem,
                []
                {
                    return std::string();
                });
    }

private:
    std::vector<Violation>& m_violations;
    std::string_view m_chapter;
};

/// 0 and 1 mean that there is no alignment.
constexpr bool isAlignment(std::uint64_t value)
{
    return (value & (value - 1)) == 0 || value == 0;
}

constexpr bool isAligned(std::uint64_t value, std::uint64_t alignment)
{
    return alignment == 0 || value % alignment == 0;
}

/// "section 3 (.text)" for messages.
std::string sectionPlace(const Image& image, std::uint64_t index);

void checkHeader(const Image& image, std::vector<Violation>& violations);
void checkSegments(const Image& image, std::vector<Violation>& violations);
void checkSections(const Image& image, std::vector<Violation>& violations);
void checkGroups(const Image& image, std::vector<Violation>& violations);
void checkSymbols(const Image& image, std::vector<Violation>& violations, Warnings& warnings);
void checkHashTables(const Image& image, std::vector<Violation>& violations);
void checkRelocations(const Image& image, const std::vector<RelocationTable>& tables,
                      std::vector<Violation>& violations);
void checkDynamic(const Image& image, const std::vector<RelocationTable>& tables,
                  std::vector<Violation>& violations, Warnings& warnings);

} // namespace elf
