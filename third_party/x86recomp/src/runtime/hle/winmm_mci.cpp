// winmm: MIDI sequencer playback through the MCI string interface
// (mciSendStringA "open x.mid type sequencer alias a", "play a notify",
// ...), the way games of the late 1990s played their music. On macOS
// the file is played by AudioToolbox's MusicPlayer on the system's
// General MIDI synthesizer. iOS has no General MIDI sound bank of its
// own: an app bundle that carries one (gs_instruments.dls, macOS's bank)
// plays through an AUMIDISynth loaded with it; without it, MusicPlayer's
// default iOS synthesizer is used. Elsewhere the commands succeed
// silently.

#include <atomic>
#include <cctype>
#include <chrono>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "runtime/hle/hle.h"
#include "runtime/hle/kernel32_state.h"
#include "runtime/hle/user32_internal.h"
#include "runtime/log.h"

#if defined(__APPLE__)
#include <AudioToolbox/AudioToolbox.h>
#include <TargetConditionals.h>
#endif

namespace recomp::hle {
namespace {

constexpr uint32_t kMmMciNotify = 0x3B9;
constexpr uint32_t kNotifySuccessful = 1, kNotifyAborted = 4;
constexpr uint32_t kErrInvalidDeviceName = 263, kErrUnrecognizedCommand = 261,
                   kErrFileNotFound = 275;

// One open sequencer device.
struct Device {
  uint32_t id = 0;
  std::string path;            // host path of the MIDI file
  uint32_t notify_hwnd = 0;    // pending "notify" of the current play
  std::atomic<bool> playing{false};
  uint64_t generation = 0;     // bumped by every play/stop, ends old watchers
#if defined(__APPLE__)
  MusicSequence seq = nullptr;
  MusicPlayer player = nullptr;
  AUGraph graph = nullptr;     // iOS: the AUMIDISynth with the bundled bank
  MusicTimeStamp length = 0;   // in beats
#endif
};

std::mutex g_mu_mci;
std::map<std::string, std::shared_ptr<Device>> g_devices;  // by alias, lower case
uint32_t g_next_id = 1;

std::string Lower(std::string s) {
  for (auto& ch : s) ch = char(std::tolower(uint8_t(ch)));
  return s;
}

std::vector<std::string> Tokens(const std::string& cmd) {
  std::vector<std::string> out;
  for (size_t i = 0; i < cmd.size();) {
    if (std::isspace(uint8_t(cmd[i]))) {
      i++;
      continue;
    }
    if (cmd[i] == '"') {
      size_t e = cmd.find('"', i + 1);
      if (e == std::string::npos) e = cmd.size();
      out.push_back(cmd.substr(i + 1, e - i - 1));
      i = e + 1;
      continue;
    }
    size_t e = i;
    while (e < cmd.size() && !std::isspace(uint8_t(cmd[e]))) e++;
    out.push_back(cmd.substr(i, e - i));
    i = e;
  }
  return out;
}

void Notify(uint32_t hwnd, uint32_t code, uint32_t id) {
  if (hwnd) user32::Post(hwnd, kMmMciNotify, code, id);
}

#if TARGET_OS_IOS
// A graph of an AUMIDISynth playing the app bundle's gs_instruments.dls
// into the output, or null when the bundle has no bank. Node 0 is the
// synthesizer. The sequence preloads the instruments it uses (preroll).
AUGraph BankSynthGraph() {
  CFURLRef bank = CFBundleCopyResourceURL(CFBundleGetMainBundle(), CFSTR("gs_instruments"),
                                          CFSTR("dls"), nullptr);
  if (!bank) return nullptr;
  AUGraph g = nullptr;
  NewAUGraph(&g);
  AudioComponentDescription synth_desc{kAudioUnitType_MusicDevice, kAudioUnitSubType_MIDISynth,
                                       kAudioUnitManufacturer_Apple, 0, 0};
  AudioComponentDescription out_desc{kAudioUnitType_Output, kAudioUnitSubType_RemoteIO,
                                     kAudioUnitManufacturer_Apple, 0, 0};
  AUNode synth = 0, out = 0;
  AUGraphAddNode(g, &synth_desc, &synth);
  AUGraphAddNode(g, &out_desc, &out);
  AUGraphOpen(g);
  AUGraphConnectNodeInput(g, synth, 0, out, 0);
  AudioUnit unit = nullptr;
  AUGraphNodeInfo(g, synth, nullptr, &unit);
  OSStatus st = AudioUnitSetProperty(unit, kMusicDeviceProperty_SoundBankURL,
                                     kAudioUnitScope_Global, 0, &bank, sizeof bank);
  CFRelease(bank);
  if (st != noErr || AUGraphInitialize(g) != noErr) {
    WarnF("mci: cannot load the bundled sound bank (%d)\n", int(st));
    DisposeAUGraph(g);
    return nullptr;
  }
  return g;
}
#endif

#if defined(__APPLE__)
bool Load(Device& d) {
  CFURLRef url = CFURLCreateFromFileSystemRepresentation(
      nullptr, reinterpret_cast<const UInt8*>(d.path.c_str()), CFIndex(d.path.size()), false);
  if (!url) return false;
  NewMusicSequence(&d.seq);
  OSStatus st = MusicSequenceFileLoad(d.seq, url, kMusicSequenceFile_MIDIType, 0);
  CFRelease(url);
  if (st != noErr) {
    DisposeMusicSequence(d.seq);
    d.seq = nullptr;
    return false;
  }
  UInt32 n = 0;
  MusicSequenceGetTrackCount(d.seq, &n);
  for (UInt32 i = 0; i < n; i++) {
    MusicTrack t;
    MusicTimeStamp len = 0;
    UInt32 size = sizeof len;
    if (MusicSequenceGetIndTrack(d.seq, i, &t) == noErr &&
        MusicTrackGetProperty(t, kSequenceTrackProperty_TrackLength, &len, &size) == noErr)
      d.length = std::max(d.length, len);
  }
#if TARGET_OS_IOS
  d.graph = BankSynthGraph();
  if (d.graph) {
    MusicSequenceSetAUGraph(d.seq, d.graph);
    AUNode synth = 0;
    AUGraphGetIndNode(d.graph, 0, &synth);
    for (UInt32 i = 0; i < n; i++) {
      MusicTrack t;
      if (MusicSequenceGetIndTrack(d.seq, i, &t) == noErr) MusicTrackSetDestNode(t, synth);
    }
  }
#endif
  NewMusicPlayer(&d.player);
  MusicPlayerSetSequence(d.player, d.seq);
  MusicPlayerPreroll(d.player);
  return true;
}

void Unload(Device& d) {
  if (d.player) {
    MusicPlayerStop(d.player);
    DisposeMusicPlayer(d.player);
  }
  if (d.seq) {
    // The sequence goes back to its own default graph, so that ours is
    // disposed of here and only here.
    if (d.graph) MusicSequenceSetAUGraph(d.seq, nullptr);
    DisposeMusicSequence(d.seq);
  }
  if (d.graph) DisposeAUGraph(d.graph);
  d.player = nullptr;
  d.seq = nullptr;
  d.graph = nullptr;
}

void Start(std::shared_ptr<Device> d, bool from_start) {
  if (!d->player) return;
  if (from_start) MusicPlayerSetTime(d->player, 0);
  MusicPlayerStart(d->player);
  d->playing = true;
  const uint64_t gen = d->generation;
  // Watches for the end of the sequence: then the play is over and its
  // notify (if any) is posted, as MCI does.
  std::thread([d, gen] {
    for (;;) {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
      std::lock_guard<std::mutex> l(g_mu_mci);
      if (d->generation != gen || !d->player) return;
      MusicTimeStamp t = 0;
      MusicPlayerGetTime(d->player, &t);
      if (t >= d->length) {
        MusicPlayerStop(d->player);
        d->playing = false;
        const uint32_t hwnd = d->notify_hwnd;
        d->notify_hwnd = 0;
        Notify(hwnd, kNotifySuccessful, d->id);
        return;
      }
    }
  }).detach();
}

void Stop(Device& d) {
  if (d.player) MusicPlayerStop(d.player);
  d.playing = false;
}
#else
bool Load(Device&) { return true; }
void Unload(Device&) {}
void Start(std::shared_ptr<Device> d, bool) { d->playing = true; }
void Stop(Device& d) { d.playing = false; }
#endif

// Ends the device's current play: its pending notify is aborted.
void Supersede(Device& d) {
  d.generation++;
  const uint32_t hwnd = d.notify_hwnd;
  d.notify_hwnd = 0;
  Notify(hwnd, kNotifyAborted, d.id);
}

uint32_t Command(const std::string& cmd, std::string* ret, uint32_t callback) {
  std::vector<std::string> tk = Tokens(cmd);
  if (tk.empty()) return kErrUnrecognizedCommand;
  const std::string verb = Lower(tk[0]);
  auto has = [&](const char* word) {
    for (size_t i = 2; i < tk.size(); i++)
      if (Lower(tk[i]) == word) return true;
    return false;
  };
  std::lock_guard<std::mutex> l(g_mu_mci);
  if (verb == "open") {
    if (tk.size() < 2) return kErrUnrecognizedCommand;
    // The element name runs up to the first keyword: unquoted paths with
    // spaces ("C:\Program Files\...") are taken whole.
    size_t k = 2;
    std::string element = tk[1];
    auto keyword = [](const std::string& t) {
      const std::string l = Lower(t);
      return l == "type" || l == "alias" || l == "shareable" || l == "wait" || l == "notify";
    };
    while (k < tk.size() && !keyword(tk[k])) element += " " + tk[k++];
    std::string alias = element;
    for (size_t i = k; i + 1 < tk.size(); i++)
      if (Lower(tk[i]) == "alias") alias = tk[i + 1];
    auto d = std::make_shared<Device>();
    d->path = HostPath(element);
    if (!Load(*d)) {
      WarnF("mci: cannot load %s\n", d->path.c_str());
      return kErrFileNotFound;
    }
    d->id = g_next_id++;
    g_devices[Lower(alias)] = d;
    *ret = std::to_string(d->id);
    return 0;
  }
  if (tk.size() < 2) return kErrUnrecognizedCommand;
  const std::string alias = Lower(tk[1]);
  if (verb == "close" && alias == "all") {
    for (auto& [a, d] : g_devices) {
      Supersede(*d);
      Unload(*d);
    }
    g_devices.clear();
    return 0;
  }
  auto it = g_devices.find(alias);
  if (it == g_devices.end()) return kErrInvalidDeviceName;
  std::shared_ptr<Device> d = it->second;
  if (verb == "play") {
    Supersede(*d);
    if (has("notify")) d->notify_hwnd = callback;
    Start(d, has("from"));
    return 0;
  }
  if (verb == "stop" || verb == "pause") {
    Supersede(*d);
    Stop(*d);
    return 0;
  }
  if (verb == "seek") {
    Supersede(*d);
    Stop(*d);
#if defined(__APPLE__)
    if (d->player) MusicPlayerSetTime(d->player, 0);
#endif
    return 0;
  }
  if (verb == "close") {
    Supersede(*d);
    Unload(*d);
    g_devices.erase(it);
    return 0;
  }
  if (verb == "status") {
    if (has("mode")) *ret = d->playing ? "playing" : "stopped";
    else if (has("ready")) *ret = "true";
    else *ret = "0";
    return 0;
  }
  if (verb == "set") return 0;  // time formats and the like
  return kErrUnrecognizedCommand;
}

// (lpstrCommand, lpstrReturnString, uReturnLength, hwndCallback)
HLE("winmm.dll", mciSendStringA, 4) {
  const std::string cmd = GStr(Arg(c, 0));
  std::string ret;
  const uint32_t err = Command(cmd, &ret, Arg(c, 3));
  if (Arg(c, 1) && Arg(c, 2)) {
    if (ret.size() > Arg(c, 2) - 1) ret.resize(Arg(c, 2) - 1);
    PutStr(Arg(c, 1), ret);
  }
  if (err) WarnF("mciSendStringA(\"%s\"): error %u\n", cmd.c_str(), err);
  return err;
}

// One MIDI output device: the synthesizer above.
HLE("winmm.dll", midiOutGetNumDevs, 0) { return 1; }

}  // namespace
}  // namespace recomp::hle
