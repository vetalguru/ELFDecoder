#pragma once

#include <optional>
#include <string>
#include <vector>

#include "elfdecoder.h"

namespace elf
{

/// What a note in a core dump says: a line for all of it, and more lines with the details.
struct CoreNoteText
{
    std::string summary;
    std::vector<std::string> details;
};

/// Decodes the notes that Linux writes about the threads, the process, the signal and the files. Nothing for
/// others, and for notes that are too short.
std::optional<CoreNoteText> coreNoteText(const Note& note, const FileHeader& header);

} // namespace elf
