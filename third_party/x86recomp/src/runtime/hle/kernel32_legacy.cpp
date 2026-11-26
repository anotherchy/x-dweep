// kernel32: what 16-bit-era code (MFC 4.x and its CRT) still calls: the
// Local* and moveable Global* heap, global atoms, the profile (INI) writer,
// and the remaining lstr* string functions.

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#include "runtime/hle/hle.h"
#include "runtime/hle/kernel32_state.h"
#include "runtime/hle/win32.h"
#include "runtime/log.h"

namespace recomp::hle {
namespace {

using namespace win32;

// ---- Local* and moveable Global* -------------------------------------------
// Handles are the block pointers themselves (GlobalAlloc does the same), so
// LMEM_MOVEABLE / GMEM_MOVEABLE blocks never move while locked and
// Lock/Unlock are the identity. Zero-init is flag 0x40 for both families.

HLE("kernel32.dll", LocalAlloc, 2) {
  return HeapAllocProcess(std::max<uint32_t>(Arg(c, 1), 1), Arg(c, 0) & 0x40);
}

// (hMem, uBytes, uFlags): LMEM_MODIFY (0x80) changes only the flags.
uint64_t ReAllocBlock(uint32_t h, uint32_t size, uint32_t flags) {
  if (flags & 0x80) return h;
  if (!h) return HeapAllocProcess(std::max<uint32_t>(size, 1), flags & 0x40);
  return HeapReAllocProcess(h, std::max<uint32_t>(size, 1));  // growth is not zeroed
}

HLE("kernel32.dll", LocalReAlloc, 3) { return ReAllocBlock(Arg(c, 0), Arg(c, 1), Arg(c, 2)); }
HLE("kernel32.dll", GlobalReAlloc, 3) { return ReAllocBlock(Arg(c, 0), Arg(c, 1), Arg(c, 2)); }

// Lock count 0 and no discard flags: blocks are never locked as far as
// Windows' bookkeeping goes, since Lock is the identity.
HLE("kernel32.dll", GlobalFlags, 1) { return 0; }
// The handle of a block given its pointer: the same value here.
HLE("kernel32.dll", GlobalHandle, 1) { return Arg(c, 0); }

// The Windows version a process expects (high word major, low word minor):
// 4.0, what MFC 4.2 checks to pick its new-shell code paths.
HLE("kernel32.dll", GetProcessVersion, 1) { return 0x00040000; }

// ---- global atoms ----------------------------------------------------------
// Case-insensitive names to atoms 0xC000..0xFFFF, with reference counts;
// "#123" names an integer atom (below 0xC000), which is not stored.

std::mutex g_atom_mu;
struct Atom {
  std::string name;
  uint32_t refs;
};
std::map<uint16_t, Atom> g_atoms;
uint16_t g_next_atom = 0xC000;

std::string Upper(std::string s) {
  for (auto& ch : s) ch = char(std::toupper(uint8_t(ch)));
  return s;
}

// An integer atom given as "#n" or as the value itself; 0 if neither.
uint16_t IntegerAtom(uint32_t arg) {
  if (arg < 0x10000) return uint16_t(arg);
  std::string s = GStr(arg);
  if (s.size() > 1 && s[0] == '#') {
    unsigned long v = std::strtoul(s.c_str() + 1, nullptr, 10);
    if (v > 0 && v < 0xC000) return uint16_t(v);
  }
  return 0;
}

uint16_t FindAtom(const std::string& name) {
  const std::string key = Upper(name);
  for (const auto& [a, e] : g_atoms)
    if (Upper(e.name) == key) return a;
  return 0;
}

HLE("kernel32.dll", GlobalAddAtomA, 1) {
  if (uint16_t a = IntegerAtom(Arg(c, 0))) return a;
  std::lock_guard<std::mutex> l(g_atom_mu);
  const std::string name = GStr(Arg(c, 0));
  if (uint16_t a = FindAtom(name)) {
    g_atoms[a].refs++;
    return a;
  }
  while (g_atoms.count(g_next_atom)) g_next_atom = g_next_atom == 0xFFFF ? 0xC000 : g_next_atom + 1;
  const uint16_t a = g_next_atom++;
  g_atoms[a] = {name, 1};
  return a;
}

HLE("kernel32.dll", GlobalFindAtomA, 1) {
  if (uint16_t a = IntegerAtom(Arg(c, 0))) return a;
  std::lock_guard<std::mutex> l(g_atom_mu);
  return FindAtom(GStr(Arg(c, 0)));
}

HLE("kernel32.dll", GlobalDeleteAtom, 1) {
  const uint16_t a = uint16_t(Arg(c, 0));
  std::lock_guard<std::mutex> l(g_atom_mu);
  auto it = g_atoms.find(a);
  if (it != g_atoms.end() && --it->second.refs == 0) g_atoms.erase(it);
  return 0;
}

// (nAtom, lpBuffer, nSize): the length copied, 0 if unknown.
HLE("kernel32.dll", GlobalGetAtomNameA, 3) {
  const uint16_t a = uint16_t(Arg(c, 0));
  std::string name;
  if (a < 0xC000) {
    name = "#" + std::to_string(a);
  } else {
    std::lock_guard<std::mutex> l(g_atom_mu);
    auto it = g_atoms.find(a);
    if (it == g_atoms.end()) return 0;
    name = it->second.name;
  }
  const uint32_t cap = Arg(c, 2);
  if (!cap) return 0;
  name = name.substr(0, cap - 1);
  PutStr(Arg(c, 1), name);
  return name.size();
}

// ---- profile (INI) files ---------------------------------------------------

std::mutex g_ini_mu;

// A path without a directory is in the Windows directory on Windows; the
// game's own directory stands in for it here.
std::string IniGuestPath(uint32_t file_va) {
  std::string f = file_va ? GStr(file_va) : "win.ini";
  if (f.find('\\') == std::string::npos && f.find(':') == std::string::npos)
    f = Game().guest_dir + "\\" + f;
  return f;
}

// (lpAppName, lpKeyName, lpString, lpFileName): a NULL key deletes the
// section, a NULL string deletes the key.
HLE("kernel32.dll", WritePrivateProfileStringA, 4) {
  if (!Arg(c, 0)) return 1;  // flushes the cache: nothing cached here
  std::lock_guard<std::mutex> l(g_ini_mu);
  const std::string guest = IniGuestPath(Arg(c, 3));
  std::vector<std::string> lines;
  {
    std::ifstream in(HostPath(guest));
    for (std::string s; std::getline(in, s);) {
      if (!s.empty() && s.back() == '\r') s.pop_back();
      lines.push_back(s);
    }
  }
  const std::string sec = Upper(GStr(Arg(c, 0)));
  const bool del_sec = !Arg(c, 1);
  const std::string key = del_sec ? "" : Upper(GStr(Arg(c, 1)));
  const bool del_key = !Arg(c, 2);
  const std::string value = del_key ? "" : GStr(Arg(c, 2));
  auto trim = [](std::string s) {
    s.erase(0, s.find_first_not_of(" \t"));
    s.erase(s.find_last_not_of(" \t") + 1);
    return s;
  };
  // Find the section [begin, end) of lines after its header.
  int header = -1;
  size_t end = lines.size();
  for (size_t i = 0; i < lines.size(); i++) {
    const std::string t = trim(lines[i]);
    if (t.size() >= 2 && t.front() == '[' && t.back() == ']') {
      if (header >= 0) {
        end = i;
        break;
      }
      if (Upper(trim(t.substr(1, t.size() - 2))) == sec) header = int(i);
    }
  }
  if (del_sec) {
    if (header >= 0) lines.erase(lines.begin() + header, lines.begin() + end);
  } else {
    if (header < 0) {
      if (del_key) return 1;
      lines.push_back("[" + GStr(Arg(c, 0)) + "]");
      header = int(lines.size()) - 1;
      end = lines.size();
    }
    bool done = false;
    for (size_t i = header + 1; i < end; i++) {
      const size_t eq = lines[i].find('=');
      if (eq == std::string::npos || Upper(trim(lines[i].substr(0, eq))) != key) continue;
      if (del_key) lines.erase(lines.begin() + i);
      else lines[i] = GStr(Arg(c, 1)) + "=" + value;
      done = true;
      break;
    }
    if (!done && !del_key) {
      // After the section's last non-empty line.
      size_t at = end;
      while (at > size_t(header) + 1 && trim(lines[at - 1]).empty()) at--;
      lines.insert(lines.begin() + at, GStr(Arg(c, 1)) + "=" + value);
    }
  }
  std::ofstream out(HostPath(guest, PathAccess::kWrite), std::ios::binary | std::ios::trunc);
  if (!out) {
    SetLastError(kErrorAccessDenied);
    return 0;
  }
  for (const auto& s : lines) out << s << "\r\n";
  return 1;
}

// ---- strings ---------------------------------------------------------------

// lstrcmp/lstrcmpi compare with the user locale's word sort, where case
// differences only break ties and lower case sorts first; for ASCII text
// that is: compare case-folded, then (lstrcmp) lower before upper.
int CompareLocale(const std::string& a, const std::string& b, bool fold_only) {
  auto lower = [](uint8_t ch) { return ch >= 'A' && ch <= 'Z' ? uint8_t(ch + 32) : ch; };
  const size_t n = std::min(a.size(), b.size());
  for (size_t i = 0; i < n; i++) {
    const uint8_t x = lower(uint8_t(a[i])), y = lower(uint8_t(b[i]));
    if (x != y) return x < y ? -1 : 1;
  }
  if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
  if (fold_only) return 0;
  for (size_t i = 0; i < n; i++)
    if (a[i] != b[i]) return std::islower(uint8_t(a[i])) ? -1 : 1;
  return 0;
}

HLE("kernel32.dll", lstrcmpA, 2) {
  return uint32_t(CompareLocale(GStr(Arg(c, 0)), GStr(Arg(c, 1)), false));
}
HLE("kernel32.dll", lstrcmpiA, 2) {
  return uint32_t(CompareLocale(GStr(Arg(c, 0)), GStr(Arg(c, 1)), true));
}

// (dst, src, iMaxLength): at most iMaxLength - 1 characters and a NUL.
HLE("kernel32.dll", lstrcpynA, 3) {
  const int32_t n = int32_t(Arg(c, 2));
  if (n <= 0) return Arg(c, 0);
  std::string s = GStr(Arg(c, 1));
  if (s.size() > size_t(n - 1)) s.resize(n - 1);
  PutStr(Arg(c, 0), s);
  return Arg(c, 0);
}

// ---- files -----------------------------------------------------------------

// Byte-range locks: the game is the only process using its files.
HLE("kernel32.dll", LockFile, 5) { return 1; }
HLE("kernel32.dll", UnlockFile, 5) { return 1; }

// (lpszLongPath, lpszShortPath, cchBuffer): long names are valid short
// names on the file systems the game sees here.
HLE("kernel32.dll", GetShortPathNameA, 3) {
  return CopyOut(Arg(c, 1), Arg(c, 2), GStr(Arg(c, 0)));
}

}  // namespace
}  // namespace recomp::hle
