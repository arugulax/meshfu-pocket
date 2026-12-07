#pragma once
#if CROSSPOINT_MESH

#include <cstddef>
#include <string>
#include <vector>

// Word suggestions for the chat keyboards.
// Built-in list: 10,000 English words (wordfreq, most frequent first) in
// flash, scanned per keystroke (about 77 KB, a few ms). Personal words come
// from recent chat messages (sent and received), so names and local words
// are offered first. No heap at idle; personal words only while a keyboard
// is open (about 2 KB).
namespace mesh::words {

constexpr size_t kMaxPersonal = 150;

// Words (2+ letters) from the most recent chat messages, newest first, unique
// (case-insensitive), at most kMaxPersonal.
void collectPersonal(std::vector<std::string>& out);

// The partial word at the end of text (letters and inner apostrophes), or "".
std::string currentPrefix(const std::string& text);

// Up to max suggestions for prefix (case-insensitive, longer than the
// prefix): personal words first, then the built-in list. When the prefix
// starts with a capital, so does the suggestion.
void suggest(const std::string& prefix, const std::vector<std::string>& personal, std::vector<std::string>& out,
             size_t max);

// Replaces the partial word at the end of text with word and a space.
void applySuggestion(std::string& text, const std::string& word);

}  // namespace mesh::words

#endif  // CROSSPOINT_MESH
