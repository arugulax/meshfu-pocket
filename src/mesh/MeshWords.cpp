#if CROSSPOINT_MESH

#include "MeshWords.h"

#include "MeshStore.h"
#include "MeshWordsData.h"

namespace mesh::words {

namespace {

constexpr size_t kPersonalMessages = 40;

char lower(const char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }
char upper(const char c) { return (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c; }
bool isLetter(const char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

bool equalsNoCase(const std::string& a, const std::string& b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i) {
    if (lower(a[i]) != lower(b[i])) return false;
  }
  return true;
}

// True when word (len bytes) starts with prefix, ignoring case, and is longer.
bool extendsPrefix(const char* word, const size_t len, const std::string& prefix) {
  if (len <= prefix.size()) return false;
  for (size_t i = 0; i < prefix.size(); ++i) {
    if (lower(word[i]) != lower(prefix[i])) return false;
  }
  return true;
}

bool alreadyIn(const std::vector<std::string>& list, const std::string& w) {
  for (const auto& x : list) {
    if (equalsNoCase(x, w)) return true;
  }
  return false;
}

std::string matchCase(std::string word, const std::string& prefix) {
  if (!prefix.empty() && prefix[0] >= 'A' && prefix[0] <= 'Z' && !word.empty()) word[0] = upper(word[0]);
  return word;
}

}  // namespace

void collectPersonal(std::vector<std::string>& out) {
  out.clear();
  std::vector<StoredMessage> recent;
  if (!store::loadRecentMessages(recent, kPersonalMessages)) return;
  for (auto it = recent.rbegin(); it != recent.rend() && out.size() < kMaxPersonal; ++it) {
    if (it->emoji) continue;
    const std::string& t = it->text;
    size_t i = 0;
    while (i < t.size() && out.size() < kMaxPersonal) {
      while (i < t.size() && !isLetter(t[i])) ++i;
      size_t j = i;
      while (j < t.size() && (isLetter(t[j]) || (t[j] == '\'' && j + 1 < t.size() && isLetter(t[j + 1])))) ++j;
      if (j - i >= 2 && j - i <= 20) {
        std::string w = t.substr(i, j - i);
        if (!alreadyIn(out, w)) out.push_back(std::move(w));
      }
      i = j;
    }
  }
}

std::string currentPrefix(const std::string& text) {
  size_t i = text.size();
  while (i > 0 && (isLetter(text[i - 1]) || (text[i - 1] == '\'' && i - 1 > 0 && isLetter(text[i - 2])))) --i;
  return text.substr(i);
}

void suggest(const std::string& prefix, const std::vector<std::string>& personal, std::vector<std::string>& out,
             const size_t max) {
  out.clear();
  if (prefix.empty() || max == 0) return;
  for (const auto& w : personal) {
    if (out.size() >= max) return;
    if (extendsPrefix(w.c_str(), w.size(), prefix) && !alreadyIn(out, w)) {
      // Names keep their capitals; plain words follow the prefix's case.
      out.push_back(isLetter(w[0]) && w[0] >= 'a' ? matchCase(w, prefix) : w);
    }
  }
  const char* p = kMeshWords;
  while (*p && out.size() < max) {
    const char* end = p;
    while (*end && *end != '\n') ++end;
    const size_t len = static_cast<size_t>(end - p);
    if (extendsPrefix(p, len, prefix)) {
      std::string w(p, len);
      if (!alreadyIn(out, w)) out.push_back(matchCase(std::move(w), prefix));
    }
    p = *end ? end + 1 : end;
  }
}

void applySuggestion(std::string& text, const std::string& word) {
  const std::string prefix = currentPrefix(text);
  text.erase(text.size() - prefix.size());
  text += word;
  text += ' ';
}

}  // namespace mesh::words

#endif  // CROSSPOINT_MESH
