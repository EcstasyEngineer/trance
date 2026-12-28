#ifndef TRANCE_SRC_TRANCE_THEME_BANK_H
#define TRANCE_SRC_TRANCE_THEME_BANK_H
#include <common/media/image.h>
#include <common/util.h>
#include <trance/media/async_streamer.h>
#include <trance/theme_rotation.h>
#include <array>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#pragma warning(push, 0)
#include <google/protobuf/repeated_field.h>
#pragma warning(pop)

namespace trance_pb
{
  class Program;
  class Session;
  class System;
  class Theme;
}

struct ThemeLoadOptions {
  // How many stills to decode for each live theme before the constructor returns. The
  // default, zero, fills the cache. A caller that runs async_update() on its own thread
  // can ask for a few, and let that thread load the rest while it opens a window.
  std::size_t initial_images = 0;
  // Display size in pixels. Stills much larger than it can show are reduced as they
  // load. Zero keeps them whole.
  uint32_t display_width = 0;
  uint32_t display_height = 0;
};

// ThemeBank keeps two Themes active at all times with a number of images
// in memory each so that a variety of these images can be displayed with no
// load delay. It also asynchronously loads a third theme into memory so that
// the active themes can be swapped out.
class ThemeBank
{
public:
  // `theme_tiers` (from SessionJsonSidecar) describes how each theme's image pool splits
  // into its own content plus inherited ancestor content, as contiguous {source, count}
  // spans in pool order. Pass an empty map for the flat behaviour: every pool is then one
  // tier and selection is a plain shuffle over the union. The other three describe the
  // text, animation and audio pools the same way.
  ThemeBank(const std::string& root_path, const trance_pb::Session& session,
            const trance_pb::System& system, const trance_pb::Program& program,
            const std::map<std::string, std::vector<std::pair<std::string, uint32_t>>>&
                theme_tiers = {},
            const std::map<std::string, std::vector<std::pair<std::string, uint32_t>>>&
                text_tiers = {},
            const std::map<std::string, std::vector<std::pair<std::string, uint32_t>>>&
                animation_tiers = {},
            const std::map<std::string, std::vector<std::pair<std::string, uint32_t>>>&
                audio_tiers = {},
            const ThemeLoadOptions& options = {});

  const std::string& get_root_path() const;
  void set_program(const trance_pb::Program& program);

  // --- Runtime control surface (#59). Render-thread only, like the get_* accessors: the
  // command channel dispatches every verb from the frame loop, so these need no locking
  // against the draw and none against each other.
  //
  // Deliberately NOT implemented by mutating the session's own enabled_theme rows, which
  // was the other obvious shape: the loaded session is live state that the F2 panel
  // autosaves, so a pin issued over a socket would eventually be written to disk as if the
  // author had chosen it. An override held here is transient by construction, and it also
  // survives a playlist program switch -- which is the behaviour a control surface wants
  // ("stay on this theme" is about the session, not about one program).
  struct ThemeListing {
    std::string name;
    // The active program's rotation weight. 0 means the program does not have it in
    // rotation at all -- it can still be pinned.
    uint32_t weight;
    // Held on a lane right now (one of the two live themes), and in the effective
    // solo set right now (program pins, or the runtime overlay if one is set).
    bool live;
    bool pinned;
    // Has anything at all to put on screen. An undrawable theme is skipped at runtime (a
    // pure container directory, or one whose drive isn't mounted), so pinning it is
    // refused rather than silently producing a black screen.
    bool drawable;
  };
  // Every theme the bank knows, name-sorted -- the answer to "what may I pin?", which
  // nothing but reading the session JSON off disk could give before.
  std::vector<ThemeListing> list_themes() const;
  // Set the runtime solo overlay to exactly these names (1 or more). One name puts
  // that theme on both lanes; two names are the live pair; three or more lottery
  // among the set for the two slots. Returns "" on success, else why not -- an
  // unknown or undrawable name. Rejected before anything changes. Does not write
  // the session proto.
  std::string set_runtime_theme_pin(const std::vector<std::string>& names);
  // Add or remove one name from the runtime overlay (F2 solo while an overlay is
  // live). Adding an unknown/undrawable name is refused. Clearing the last name
  // releases the overlay back to the program's own pins.
  std::string toggle_runtime_theme_pin(const std::string& name);
  // Release the overlay: straight back to the program's own rotation.
  void clear_runtime_theme_pin();
  const std::vector<std::string>& runtime_theme_pin() const;
  // Caller-supplied words for every text draw, in place of the theme pools (`text pin`).
  // Empty vector = release. This is the runtime word-pool override the grammar's content
  // vocabulary can't express (`content ::= primary | secondary | runtime` -- a pattern
  // cannot carry a literal string), and it lives here because get_text is the single funnel
  // every text verb (`word`/`caption`/`subtext`/`line`) already draws through, so no
  // grammar or draw-op change is needed to reach it.
  void set_pinned_text(std::vector<std::string> words);
  const std::vector<std::string>& pinned_text() const;

  // Advance animation frames.
  void advance_frames();
  // Get a random loaded in-memory image, text string, etc.
  //
  // These are called from the main (rendering) thread and can upload
  // images from RAM to video memory on-demand.
  //
  // NEVER BLACK. Both fall back to the other kind of content and then to the lane's last
  // good frame, so a draw op only ever produces nothing when the lane has shown nothing
  // at all yet. The two are a preference, not a partition: a theme that is nothing but
  // gifs (a folder of animations, `theme.size == 0`) serves every `image` draw from its
  // animations, and a theme with no gifs serves every `anim` draw from its stills.
  // Enforcing that here rather than in the grammar is deliberate -- a pattern asks for
  // the LOOK it wants, and which of the two a given folder happens to hold is not
  // something the pattern author can know.
  // Optional provenance distinguishes a fresh pick from a drawable last-good fallback.
  Image get_image(bool alternate, bool* from_current_theme = nullptr);
  Image get_animation(bool alternate);
  // A pick from this lane's CURRENT theme only -- a resident still, or the live
  // animation frame -- with NO last-good fallback. Empty when the theme genuinely has
  // nothing to give at this instant (nothing resident yet, or a transient selection
  // miss).
  //
  // A refresh must not accept the previous theme's last-good frame as fresh.
  // Image::operator bool() only says drawable, so use this no-fallback method or
  // get_image's explicit provenance when deciding whether to mark a capture current.
  Image get_current_theme_image(bool alternate);
  // Bumped whenever the theme occupying this lane changes. The single question a holder
  // of a captured Image needs answered: "is what I am holding still from the theme that
  // is on this lane?" Incremented in advance_theme(), the only place lane occupancy
  // changes after construction, so it catches every swap path rather than the callers
  // that happen to exist today.
  uint32_t lane_generation(bool alternate) const;
  // True when the theme on this lane has no still images at all, so every get_image on
  // it is really a frame of one of its animations.
  //
  // The draw side needs this, not just the load side. An `image` effect CAPTURES one
  // Image into a register and the render block redraws that captured value every frame
  // for the rest of the cut -- which is right for a still and freezes a gif on one frame.
  // Knowing the lane is animation-backed is what lets the renderer re-read the live frame
  // instead. See VisualApiImpl::render_image.
  bool lane_is_animation_only(bool alternate) const;
  const std::string& get_text(bool alternate, bool exclusive);
  const std::string& get_font(bool alternate);
  // Random pick from the active theme's precanned audio pool; empty
  // string when the theme has no audio_path entries. Same shape as get_font --
  // the grammar (not ThemeBank) decides when/how loud to play the result.
  const std::string& get_audio(bool alternate);

  // Allow an animation to change this frame.
  void change_animation(bool alternate);
  // If the next theme has been fully loaded, swap it out for one of the two
  // active themes.
  bool change_themes();
  bool swaps_to_match_theme() const;

  // Scheduled theme rotation. Milliseconds of ACTIVE playback: the main loop calls
  // advance_rotation_ms only while not paused and not hidden, and the interval does
  // not scale with global_fps. The director calls rotation_section_changed when the
  // pattern moves to its next section; in chance mode that is one roll. set_rotation
  // leaves the clock alone when the setting is unchanged, so a weight edit that
  // re-pushes the program cannot postpone a swap. acknowledge_rotation runs only after a scheduled
  // change_themes succeeds and resets the clock to zero. A cache miss or an empty
  // pool stays due. Director::update is the production caller for those notes.
  // request_advance is the F2 "next" button: the same change_themes attempt, kept
  // until the cache can take it, in every mode, off included.
  void set_rotation(ThemeRotationClock::Mode mode, uint32_t seconds, uint32_t percent);
  void rotation_section_changed();
  void advance_rotation_ms(uint64_t ms);
  bool rotation_due() const;
  void acknowledge_rotation();
  void note_rotation_waiting();
  void note_rotation_empty();
  uint64_t rotation_remaining_ms() const;
  // "rotation=20s rotation_remaining_ms=20000 rotation_last=none"
  // or "rotation=25% rotation_remaining_ms=0 rotation_last=none"
  // or "rotation=off rotation_remaining_ms=0 rotation_last=off".
  std::string rotation_status() const;
  // False when nothing pinned and nothing has positive weight. A scheduled
  // rotation then stays due with last=empty-pool and does not advance.
  bool rotation_has_candidate() const;
  void request_advance();
  bool advance_requested() const;
  void clear_advance_request();

  // Called from separate update thread to perform async loading/unloading.
  void async_update();
  // Called once from that thread if it has a current GL context of its own, before the
  // first async_update(). Textures are then uploaded there instead of on the render thread,
  // once advance_frames() has confirmed that the two contexts really share them.
  void begin_loader_uploads();

  // Read-only snapshot of the bank's internal state for the debug overlay.
  // Slots map to the active-theme queue: [0] unloading, [1] primary (used by
  // get_image(false)), [2] alternate (get_image(true)), [3] loading next.
  struct DebugSnapshot {
    struct Slot {
      bool valid;
      std::string name;
      // Images only -- `loaded` is what the cache holds, `total` the theme's whole
      // image pool.
      uint32_t loaded;
      uint32_t total;
      // Animations the theme owns. Reported separately because it is NOT part of the
      // loaded/total ratio: gifs are streamed on demand, never cached like stills. A
      // theme that is a folder of nothing but gifs therefore reads 0/0 images and is
      // perfectly healthy -- which is exactly what a reader took for "nothing loaded,
      // hence the black screen", so the count has to be on screen next to the ratio.
      uint32_t animations;
      uint32_t failed;
    };
    std::array<Slot, 4> slots;
    std::vector<std::pair<std::string, uint32_t>> enabled_weights;
    // Comma-joined effective solo set (program pins, or the runtime overlay).
    std::string pinned;
    uint32_t image_cache_size;
    uint32_t swaps_to_match;
  };
  DebugSnapshot debug_snapshot() const;

private:
  uint32_t cache_per_theme() const;
  static const std::size_t switch_cooldown = 500;
  static const std::size_t last_image_count = 8;

  // Data for each possible theme.
  struct ThemeInfo {
    // Number of images.
    const std::size_t size;
    // Whether the theme is enabled in the theme shuffler.
    bool enabled;
    // Used for synchronizing image loads.
    std::mutex load_mutex;
    // Used for synchronizing theme changes.
    std::atomic<std::size_t> loaded_size;
    // Indexes of images that this theme has caused to be loaded.
    std::vector<std::size_t> loaded_index;
    // Shuffler for loading images; maps onto all_images.
    Shuffler load_shuffler;
    // Shuffler for picking loaded images; also maps onto all_images. Stays the union of
    // every tier, so loading, recency bookkeeping and the no-tiers case all use it.
    Shuffler image_shuffler;
    // Shuffler for choosing animations. Maps on to all_animations.
    Shuffler animation_shuffler;
    // All font paths for this theme.
    std::vector<std::string> font_paths;
    // All precanned audio paths for this theme.
    std::vector<std::string> audio_paths;
    // All texts for this theme.
    std::vector<std::string> text_lines;
    // Lookup from text to index.
    std::unordered_map<std::string, std::vector<std::size_t>> text_lookup;
    // Shuffler for choosing text lines. Maps on to text_lines above.
    Shuffler text_shuffler;
    // Theme name (for the debug overlay). Value-initialized by the aggregate
    // construction in the constructor and assigned immediately afterwards.
    std::string name;

    // --- Tiered selection. Declared LAST on purpose: ThemeInfo is aggregate-initialized
    // positionally in the constructor, so a field inserted higher up silently shifts
    // every initializer after it. Trailing members are value-initialized, which is
    // exactly right here (empty = "this theme has no tiers").
    //
    // One shuffler per TIER of the pool (tier 0 = the theme's own images, the rest its
    // ancestor chain), each covering only that tier's indices. Empty when the theme
    // inherits nothing, in which case image_shuffler is used directly.
    //
    // Why tiers exist: a plain union samples by raw file count, so a 10-image folder
    // inheriting a 280-image parent shows the parent ~97% of the time no matter what the
    // rotation weights say -- directory size silently overrides intent. Picking a tier by
    // weight FIRST and an image within it second makes the weights mean what they look
    // like they mean.
    std::vector<Shuffler> tier_shufflers;
    // Parallel to tier_shufflers: the source theme each tier came from, so set_program
    // can re-read its rotation weight without rebuilding anything.
    std::vector<std::string> tier_sources;
    // Parallel to tier_shufflers: each tier's current weight, refreshed by set_program.
    std::vector<uint32_t> tier_weights;
    // Parallel to tier_shufflers: which _all_images indices each tier owns.
    //
    // Load/unload/failure bookkeeping MUST be applied only to the tiers that actually
    // contain the index. The flat image_shuffler keeps loaded images exactly one priority
    // level above unloaded ones, and Shuffler::next() returns a member of the HIGHEST
    // level -- so a stray +1 on an index a tier does not own would leave it above that
    // tier's own failed members (which sit at 0 after their base priority is stripped)
    // and let another tier's image be drawn from it.
    std::vector<std::unordered_set<std::size_t>> tier_members;
    // Parallel to tier_shufflers: the same split applied to the LOAD side.
    //
    // Residency has to be built with the distribution selection SAMPLES with. Loading flat
    // over the merged pool makes the resident set proportional to tier SIZE while
    // selection is proportional to tier WEIGHT, so the tier the weights favour is usually
    // not in RAM when it is picked. Measured on 10 images inheriting 280 at 4:1 with a
    // 21-image cache: 0.9 of the 10 resident, 75% of picks finding nothing resident, and
    // the own tier taking 4% of frames instead of the intended 80%.
    std::vector<Shuffler> tier_load_shufflers;
    // Parallel to tier_shufflers: how many of the tier's members are currently resident,
    // so a fully-resident tier can be held out of the weighted load pick instead of
    // spending cache slots re-loading what it already has.
    std::vector<std::size_t> tier_loaded_count;
    // Whether the theme has anything at all to put on screen (images, animations or text).
    // Assigned right after the aggregate construction, like `name`.
    bool drawable = false;

    // Which _all_images / _all_animations indices this theme actually owns (the resolved
    // pool, inheritance already folded in). Assigned after construction, like `name`.
    //
    // Shuffler cannot answer this itself: membership is encoded as "priority above the
    // 0 everything starts at", so a theme whose members have all been decreased to 0 --
    // or that never had any -- makes next() draw from the whole pool instead. These sets
    // are what the selection paths check the answer against, so a theme can never draw
    // another theme's content. See do_load_animation.
    std::unordered_set<std::size_t> image_members;
    std::unordered_set<std::size_t> animation_members;
    // Undecoded or healthy images. Failed files consume neither a resident cache slot
    // nor a load target; atomic because the render thread gates theme swaps on it.
    std::atomic<std::size_t> available_size{0};
    std::vector<std::size_t> tier_failed_count;

    // Weighted sources for the pools that have no residency to track. `members` index
    // text_lines / _all_animations / audio_paths. Left empty when a pool has fewer than
    // two non-empty sources, which is then the plain pick over the whole pool.
    struct MediaTier {
      std::string source;
      uint32_t weight = 1;
      std::vector<std::size_t> members;
    };
    std::vector<MediaTier> text_tiers;
    std::vector<MediaTier> animation_tiers;
    std::vector<MediaTier> audio_tiers;
  };

  // Data for each possible image.
  struct ImageInfo {
    const std::string path;
    // Reference count; corresponds to ThemeInfo::loaded_index.
    uint32_t use_count;
    std::unique_ptr<Image> image;
    // The file failed to load once; never retried and never handed to the
    // draw (image_shuffler) path, so a bad file can't poison a slot with a
    // blank texture or burn CPU on repeated decode attempts.
    bool failed = false;
  };

  void advance_theme();
  bool all_loaded() const;
  bool all_unloaded() const;
  bool queue_occupants_ready() const;
  void install_empty_fallback();
  void recompute_theme_swaps();
  void note_rotation(ThemeRotationClock::Last blocked);
  // Recomputes which themes are enabled, their rotation weights and the effective
  // solo set, from the active program and then from the runtime overlay on top of
  // it. Called by set_program and by every runtime-pin change.
  void apply_theme_selection();
  // Next theme index from the current solo set / weights. Isolated so advance_theme
  // can stay a queue-shift plus a pick.
  std::size_t pick_next_theme_index();

  // The still half of get_image: the tiered/flat shuffle over this theme's own RESIDENT
  // images, plus the recency bookkeeping a successful pick owes the other themes. Returns
  // an empty Image when the theme has no images or none of them are loaded yet. Does NOT
  // fall back to anything -- that is what lets get_animation use it as its own fallback
  // without the two calling each other in a circle.
  Image get_still_image(bool alternate);
  // The raw current frame of a lane's animation streamer, uploaded. Empty when the lane
  // has no animation (a theme with no gifs of its own) or is between them.
  Image get_animation_frame(bool alternate);

  // Called from the async_update thread and can load images from files
  // into RAM as necessary.
  void do_swap(std::size_t active_theme_index);
  // Returns whether it had an image to load.
  bool do_reconcile(ThemeInfo& theme);
  void do_load(ThemeInfo& theme);
  void do_unload(ThemeInfo& theme);
  // The returned tag is the lane's ThemeInfo* at pick time (read once, so the pick and
  // the tag can never disagree). AsyncStreamer carries it so a streamer preloaded under
  // one theme is detectably stale once the lane holds another -- the mechanism that used
  // to put the unloading theme's animation on screen after every swap.
  StreamerLoad do_load_animation(bool alternate);
  void do_video_upload(const Image& image) const;
  void do_purge();

  const std::string _root_path;
  // Data for all images.
  std::vector<ImageInfo> _all_images;
  std::vector<std::size_t> _last_images;
  std::vector<std::string> _all_animations;
  // Parallel to _all_animations: file failed to load once, never retried
  // (AsyncStreamer::async_update asks for a replacement streamer every 10ms
  // tick, so a retryable failure means reopening/reparsing the file ~100x/s).
  // Async-thread-only (do_load_animation + constructor).
  std::vector<bool> _animation_dead;
  std::string _last_text;
  // Last valid image handed out per lane ([0] primary, [1] alternate), held so
  // a theme with nothing currently drawable repeats the previous image instead
  // of flashing an empty (black) frame. Render-thread-only.
  std::array<Image, 2> _last_good_image;
  // A still standing in for an animation on a theme that has no gifs of its own
  // (get_animation's fallback). Latched so the substitute holds steady the way a real
  // animation would -- re-picked when the next animation is requested (change_animation)
  // or when the lane's occupancy changes (generation mismatch) -- rather than re-rolling
  // the shuffler on every read, which strobed a new random still on every FRAME of an
  // anim cut. Render-thread-only, like _last_good_image.
  struct AnimFallback {
    Image image;
    uint32_t generation = 0;
  };
  std::array<AnimFallback, 2> _anim_fallback;

  std::unique_ptr<AsyncStreamer> _streamer;
  std::unique_ptr<AsyncStreamer> _alt_streamer;
  // [0] primary, [1] alternate. Bumped by advance_theme() when the lane's theme actually
  // changed. See lane_generation(). (The streamers themselves no longer need a
  // theme-changed flag: they compare each streamer's load-time tag against the lane's
  // live ThemeInfo*, which cannot miss a swap or be reset out from under a reader the
  // way the old cross-thread bools could.)
  std::array<uint32_t, 2> _lane_generation = {0, 0};
  bool _change_animation = false;
  bool _alt_change_animation = false;

  // Maps theme name to index in theme vector.
  std::unordered_map<std::string, std::size_t> _theme_map;
  std::unordered_map<std::string, uint32_t> _enabled_theme_weights;
  // Effective solo set after apply_theme_selection: program EnabledTheme.pinned
  // rows, or the runtime overlay if one is set. Empty = weighted rotation.
  std::vector<std::string> _pinned_themes;
  // The active program, kept so a runtime pin can be released back to ITS rotation rather
  // than to a guess. Null until the first set_program (the constructor takes a program but
  // builds the theme table from the session).
  const trance_pb::Program* _program = nullptr;
  // `theme pin` (#59): 1+ names, empty when no overlay. Applied on top of whatever the
  // program says, by apply_theme_selection. Does not write the proto.
  std::vector<std::string> _runtime_theme_pin;
  // `text pin` (#59): every text draw serves from these words instead of the theme pools.
  // Round-robin rather than shuffled -- "display exactly these words" wants each of them
  // shown, predictably, and a single pinned word must read as a constant.
  std::vector<std::string> _pinned_text;
  // The word on screen, and whether the main text has drawn since the pin was set.
  std::size_t _pinned_text_index = 0;
  bool _pinned_text_started = false;
  // Vector of themes.
  std::vector<std::unique_ptr<ThemeInfo>> _themes;
  // Currently-active themes in queue.
  std::array<std::atomic<ThemeInfo*>, 4> _active_themes;
  // Covers a whole queue shift and the async thread's decision to unload the
  // front. The four atomics are published one store at a time; without this,
  // the worker can authorize the front it snapped and unload that theme after
  // a later shift has put it on a live slot.
  std::recursive_mutex _active_queue_mutex;

  const uint32_t _image_cache_size;
  uint32_t _swaps_to_match_theme;
  bool _advance_requested = false;
  ThemeRotationClock _rotation;
  // Used only when the program enables nothing drawable, so the four slots are
  // never null and image reads have an inert theme to land on.
  std::unique_ptr<ThemeInfo> _empty_fallback;
  uint32_t _updates;
  uint32_t _global_fps;
  std::atomic<uint32_t> _cooldown;

  mutable std::mutex _purge_mutex;
  mutable std::vector<std::shared_ptr<const uint8_t>> _purgeable_images;

  // Guards ImageInfo::image. Two themes can share a file, so neither theme's load_mutex
  // stops the loader from replacing it under a reader.
  std::mutex _resident_mutex;
  ImageSizeLimit _image_size_limit;
  static const int upload_probe_width = 7;
  std::atomic<uint32_t> _upload_probe{0};
  std::atomic<bool> _loader_uploads{false};
};

#endif
