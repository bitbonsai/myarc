#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/strings/string_number_conversions.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "myarc/boosts_service.h"
#include "myarc/bridge.rs.h"
#include "myarc/direct_sync_files.h"
#include "myarc/feed_viewer_policy.h"
#include "myarc/folder_popover_logic.h"
#include "myarc/library_logic.h"
#include "myarc/media_library_service.h"
#include "myarc/mini_player_playback.h"
#include "myarc/screenshot.h"
#include "myarc/sidebar_tint.h"
#include "myarc/spaces_index.h"
#include "myarc/workspace_service.h"
#include "services/network/public/cpp/content_security_policy/content_security_policy.h"
#include "services/network/public/mojom/content_security_policy.mojom.h"
#include "services/network/public/mojom/web_sandbox_flags.mojom.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "url/gurl.h"

namespace {

bool CheckMiniPlayer() {
  uint64_t sequence = 0;
  myarc::MiniPlayerPlayback a, b;
  const auto hidden = a.Rank(false);
  a.Update(false, true, false, sequence);
  if (a.Rank(false) != hidden)
    return false;
  a.Update(true, true, false, sequence);
  b.Update(true, true, false, sequence);
  a.Update(true, true, false, sequence);
  if (b.Rank(false) <= a.Rank(false) || b.Rank(true) != hidden)
    return false;
  b.Update(false, true, false, sequence);
  if (a.Rank(false) <= b.Rank(false) || b.Rank(false) == hidden)
    return false;
  a.Update(false, false, true, sequence);
  if (!a.playing || a.Rank(false) <= b.Rank(false))
    return false;
  a.dismissed = true;
  a.Update(true, true, false, sequence);
  if (a.Rank(false) != hidden)
    return false;
  a.Update(false, true, false, sequence);
  a.Update(true, true, false, sequence);
  b.Update(false, false, false, sequence);
  return a.Rank(false) > hidden && b.Rank(false) == hidden;
}

bool CheckDiaImport() {
  using namespace myarc::foundation;
  const auto bytes = [](const std::string& value) {
    return rust::Slice<const uint8_t>(
        reinterpret_cast<const uint8_t*>(value.data()), value.size());
  };
  if (std::string(dia_profile_directory(bytes("{}"))) != "Default" ||
      std::string(dia_profile_directory(
          bytes(R"({"profile":{"last_used":"Profile 1","info_cache":{}}})"))) !=
          "Profile 1" ||
      !dia_profile_directory(
           bytes(R"({"profile":{"last_used":"../outside","info_cache":{}}})"))
           .empty()) {
    return false;
  }
  auto workspace = new_workspace();
  const std::string input = R"dia({"roots":{"bookmark_bar":{"children":[
    {"type":"folder","name":"Reading","children":[
      {"type":"url","name":"Example","url":"https://example.test/dia"},
      {"type":"url","name":"Unsafe","url":"javascript:alert(1)"}
    ]}
  ]}}})dia";
  auto data = myarc::WorkspaceService::ParseArcExport(base::as_byte_span(input),
                                                      false, {}, true);
  const auto preview = preview_dia_import(*workspace, *data);
  if (!preview.ok || preview.new_pins != 1 || preview.new_folders != 1 ||
      preview.skipped_count != 1) {
    return false;
  }
  const auto applied = apply_dia_import(*workspace, *data);
  const auto retry = apply_dia_import(*workspace, *data);
  if (!applied.ok || !applied.first_space || !retry.ok || retry.new_pins ||
      retry.new_folders || retry.new_spaces || retry.kept_pins != 1) {
    return false;
  }
  auto malformed = parse_dia_bookmarks(bytes("{broken"));
  auto oversized = parse_dia_bookmarks(
      bytes(std::string(dia_bookmarks_max_bytes() + 1, ' ')));
  if (preview_dia_import(*workspace, *malformed).ok ||
      apply_dia_import(*workspace, *oversized).ok) {
    return false;
  }
  const auto profiles = dia_profiles(bytes(
      R"({"profile":{"profiles_order":["Default","Profile 1"],"info_cache":{"Default":{"name":"Personal"},"Profile 1":{"name":"Work"},"Guest":{"name":"Guest","is_ephemeral":true}}}})"));
  if (profiles.size() != 2 || std::string(profiles[0].directory) != "Default" ||
      std::string(profiles[0].name) != "Personal" ||
      std::string(profiles[1].directory) != "Profile 1" ||
      std::string(profiles[1].name) != "Work") {
    return false;
  }
  auto multi = new_dia_export();
  if (!add_dia_profile_bookmarks(*multi, "Default", "Personal", bytes(input),
                                 true) ||
      !add_dia_profile_bookmarks(*multi, "Profile 1", "Work", bytes(input),
                                 true)) {
    return false;
  }
  myarc::WorkspaceService::CanonicalizeArcExport(*multi);
  const auto mapped = arc_export_profiles(*multi);
  if (mapped.size() != 2 || std::string(mapped[0].arc_name) != "Personal" ||
      !mapped[0].myarc_name.empty() ||
      std::string(mapped[1].arc_name) != "Work" ||
      std::string(mapped[1].myarc_name) != "Work") {
    return false;
  }
  auto ws0 = new_workspace();
  auto ws1 = new_workspace();
  const auto p0 = preview_arc_import(*ws0, *multi, 0);
  const auto p1 = preview_arc_import(*ws1, *multi, 1);
  if (!p0.ok || p0.new_pins != 1 || !p1.ok || p1.new_pins != 1) {
    return false;
  }
  const std::string live_json =
      R"({"status":"ok","profiles":[{"name":"Personal","pinned":[{"url":"https://example.test/pin","title":"Pin"}]},{"name":"Work","pinned":[{"url":"https://example.test/work","title":"Work"}]}]})";
  auto live = parse_dia_live_profiles(bytes(live_json));
  if (!merge_dia_profile_bookmarks(*live, "Personal", bytes(input))) {
    return false;
  }
  myarc::WorkspaceService::CanonicalizeArcExport(*live);
  auto lws0 = new_workspace();
  auto lws1 = new_workspace();
  const auto lp0 = preview_arc_import(*lws0, *live, 0);
  const auto lp1 = preview_arc_import(*lws1, *live, 1);
  return lp0.ok && lp0.new_spaces == 2 && lp0.new_pins == 2 &&
         lp0.new_folders == 1 && lp1.ok && lp1.new_spaces == 1 &&
         lp1.new_pins == 1;
}

bool CheckFeedStoreLoadFailures() {
  using namespace myarc::foundation;
  auto store = feed_store_new();
  if (!feed_store_subscribe(*store, "https://example.test/rss", "Kept", "", 1,
                            1)
           .ok) {
    return false;
  }
  const std::string before(feed_store_save_json(*store));
  const auto load = [&](const std::string& bytes) {
    return feed_store_load_json(
        *store,
        rust::Slice<const uint8_t>(
            reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()));
  };
  if (load("{broken") || std::string(feed_store_save_json(*store)) != before ||
      load(std::string(feed_max_bytes() + 1, ' ')) ||
      std::string(feed_store_save_json(*store)) != before) {
    return false;
  }
  auto empty = feed_store_new();
  return load(std::string(feed_store_save_json(*empty))) &&
         !feed_store_is_subscribed(*store, "https://example.test/rss") &&
         load(before) &&
         feed_store_is_subscribed(*store, "https://example.test/rss");
}

// A Live Folder's posts, their read state and its open state cross the bridge.
bool CheckFeedLiveEntries() {
  using namespace myarc::foundation;
  const std::string url = "https://example.test/rss";
  auto store = feed_store_new();
  if (!feed_store_subscribe(*store, url, "Blog", "", 1, 1).ok ||
      feed_store_is_expanded(*store, url) ||
      !feed_store_set_expanded(*store, url, true) ||
      !feed_store_is_expanded(*store, url)) {
    return false;
  }
  const std::string body =
      "<rss version=\"2.0\"><channel><title>Blog</title>"
      "<item><guid>a</guid><title>A</title>"
      "<link>https://example.test/a</link></item>"
      "<item><guid>b</guid><title>B</title>"
      "<link>https://example.test/b</link></item></channel></rss>";
  const auto entries = [&](const std::string& bytes) {
    return feed_store_live_entries(
        *store, url,
        rust::Slice<const uint8_t>(
            reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()));
  };
  if (!feed_store_mark_item_read(*store, url, "a")) {
    return false;
  }
  const auto posts = entries(body);
  return posts.size() == 2 && std::string(posts[0].id) == "a" &&
         !posts[0].unread && posts[1].unread &&
         std::string(posts[1].link) == "https://example.test/b" &&
         feed_store_is_item_read(*store, url, "a") &&
         !feed_store_is_item_read(*store, url, "b") &&
         std::string(feed_store_subscription_url(*store, url + "#top")) ==
             url &&
         feed_store_subscription_url(*store, "https://no.test/").empty() &&
         entries("<html>").empty();
}

bool CheckFeedViewerPolicy() {
  using namespace network::mojom;
  const auto policies = network::ParseContentSecurityPolicies(
      myarc::kFeedViewerCsp, ContentSecurityPolicyType::kEnforce,
      ContentSecurityPolicySource::kHTTP, GURL("https://example.test/rss"));
  if (policies.size() != 1 || !policies[0]->parsing_errors.empty()) {
    return false;
  }
  const auto flags = static_cast<uint32_t>(policies[0]->sandbox);
  const auto script = policies[0]->directives.find(CSPDirectiveName::ScriptSrc);
  // Opaque origin, inline scripts enabled, article popups leave the sandbox.
  return script != policies[0]->directives.end() &&
         script->second->allow_inline &&
         (flags & static_cast<uint32_t>(WebSandboxFlags::kOrigin)) &&
         !(flags & static_cast<uint32_t>(WebSandboxFlags::kScripts)) &&
         !(flags & static_cast<uint32_t>(WebSandboxFlags::kPopups)) &&
         !(flags &
           static_cast<uint32_t>(
               WebSandboxFlags::kPropagatesToAuxiliaryBrowsingContexts));
}

bool CheckWorkspaceRecords() {
  using namespace myarc::foundation;
  auto model = new_workspace();
  auto space = create_space(*model, "Research");
  auto window = create_window(*model, space.id);
  auto item = add_temporary_item(*model, 1);
  if (!space.ok || !window.ok || !item.ok ||
      select_item(*model, window.id, item.id).ok ||
      !select_item(*model, 1, item.id).ok) {
    return false;
  }
  if (!set_placement(*model, item.id, PlacementKind::Pin, 1, true,
                     "https://example.test/saved")
           .ok ||
      !live_tab_closed(*model, item.id).ok ||
      sidebar_snapshot(*model, 1).pins.size() != 1 ||
      // The Library's Space cards list Pins of Spaces a window isn't showing.
      !sidebar_snapshot(*model, window.id).pins.empty() ||
      sidebar_snapshot(*model, window.id).space_pins.size() != 1 ||
      sidebar_snapshot(*model, window.id).space_pins[0].owner_id != 1 ||
      set_placement(*model, item.id, PlacementKind::Favorite, 1, true,
                    "javascript:alert(1)")
          .ok ||
      set_placement(*model, item.id, PlacementKind::Pin, 1, true,
                    "ftp://example.test/")
          .ok ||
      !set_placement(*model, item.id, PlacementKind::Favorite, 1, false, "")
           .ok ||
      !select_item(*model, window.id, item.id).ok) {
    return false;
  }
  auto sidebar = sidebar_snapshot(*model, window.id);
  if (!sidebar.ok || sidebar.current_space.id != space.id ||
      sidebar.favorites.size() != 1 || sidebar.selected_item_id != item.id ||
      !sidebar.pins.empty() || !sidebar.temporary.empty() ||
      !sidebar.space_pins.empty() ||
      std::string(sidebar.favorites[0].canonical_url) !=
          "https://example.test/saved") {
    return false;
  }
  auto restored = new_workspace();
  if (!restore_snapshot(*restored, export_snapshot(*model)).ok ||
      sidebar_snapshot(*restored, window.id).selected_item_id != item.id) {
    return false;
  }
  auto invalid = export_snapshot(*model);
  invalid.items[0].placement = static_cast<PlacementKind>(255);
  if (restore_snapshot(*restored, std::move(invalid)).ok ||
      sidebar_snapshot(*restored, window.id).favorites.size() != 1) {
    return false;
  }
  invalid = export_snapshot(*model);
  invalid.version++;
  if (restore_snapshot(*restored, std::move(invalid)).ok)
    return false;
  invalid = export_snapshot(*model);
  invalid.spaces[0].name = std::string(bridge_limits().name_bytes + 1, 'x');
  if (restore_snapshot(*restored, std::move(invalid)).ok)
    return false;
  invalid = export_snapshot(*model);
  for (size_t i = invalid.items.size(); i <= bridge_limits().items; ++i) {
    invalid.items.push_back(ItemRecord{});
  }
  if (restore_snapshot(*restored, std::move(invalid)).ok)
    return false;
  if (!remove_saved_item(*model, item.id).ok ||
      sidebar_snapshot(*model, window.id).selected_item_id != 0 ||
      !select_space(*model, window.id, 1).ok ||
      !close_window(*model, window.id).ok ||
      sidebar_snapshot(*model, window.id).ok) {
    return false;
  }
  auto temporary = add_temporary_item(*model, 1);
  return temporary.ok && !remove_saved_item(*model, temporary.id).ok &&
         live_tab_closed(*model, temporary.id).ok &&
         sidebar_snapshot(*model, 1).temporary.empty();
}

// Reset and Reveal must find canonical Pins even in closed nested folders
// while the entire Pins section is collapsed. Other Spaces stay excluded.
bool CheckCollapsedPinnedSnapshot() {
  using namespace myarc::foundation;
  auto model = new_workspace();
  const auto parent = create_folder(*model, 1, "Parent");
  const auto child = create_folder_in(*model, 1, parent.id, "Child");
  const auto pin = add_temporary_item(*model, 1);
  const auto other_space = create_space(*model, "Other");
  const auto other_pin = add_temporary_item(*model, other_space.id);
  if (!parent.ok || !child.ok || !pin.ok || !other_space.ok || !other_pin.ok ||
      !set_placement(*model, pin.id, PlacementKind::Pin, 1, true,
                     "https://example.test/saved").ok ||
      !move_pin_to_folder(*model, pin.id, child.id, 0).ok ||
      !set_placement(*model, other_pin.id, PlacementKind::Pin, other_space.id,
                     true, "https://other.test/").ok ||
      !reveal_item(*model, 1, pin.id).ok ||
      !set_folder_open(*model, parent.id, false).ok ||
      !set_folder_open(*model, child.id, false).ok ||
      !set_pins_collapsed(*model, 1, true).ok) {
    return false;
  }
  const auto sidebar = sidebar_snapshot(*model, 1);
  return sidebar.ok && sidebar.pins_collapsed &&
         sidebar.selected_item_id == pin.id && sidebar.pins.size() == 1 &&
         sidebar.pins[0].id == pin.id && sidebar.pins[0].has_url &&
         std::string(sidebar.pins[0].canonical_url) ==
             "https://example.test/saved" &&
         sidebar.folders.size() == 2 && !sidebar.folders[0].open &&
         !sidebar.folders[1].open && sidebar.folders[1].parent_id == parent.id &&
         sidebar.folders[1].items.size() == 1 &&
         sidebar.folders[1].items[0] == pin.id;
}

bool CheckR2Records() {
  using namespace myarc::foundation;
  auto model = new_workspace();
  auto space = create_space(*model, "Other");
  auto first = add_temporary_item(*model, space.id);
  auto second = add_temporary_item(*model, space.id);
  auto orphan = add_temporary_item(*model, 1);
  const uint64_t live[] = {first.id, second.id};
  if (!space.ok || !first.ok || !second.ok || !orphan.ok ||
      !reconcile_live_items(*model, rust::Slice<const uint64_t>(live, 2)).ok ||
      !sidebar_snapshot(*model, 1).temporary.empty() ||
      !reveal_item(*model, 1, first.id).ok ||
      sidebar_snapshot(*model, 1).current_space.id != space.id ||
      !move_item_before(*model, second.id, first.id).ok ||
      sidebar_snapshot(*model, 1).temporary[0].id != second.id ||
      !set_placement(*model, first.id, PlacementKind::Favorite, 1, true,
                     "https://example.test/saved")
           .ok ||
      !unsave_item(*model, first.id, space.id).ok ||
      sidebar_snapshot(*model, 1).temporary[1].has_url ||
      !set_placement(*model, first.id, PlacementKind::Pin, space.id, true,
                     "about:blank")
           .ok ||
      !unsave_item(*model, first.id, 0).ok) {
    return false;
  }
  return !reveal_item(*model, 1, first.id).ok &&
         sidebar_snapshot(*model, 1).temporary.size() == 1;
}

bool CheckNativeSnapshotBounds() {
  using namespace myarc::foundation;
  using myarc::internal::CanonicalizeUrls;
  auto model = new_workspace();
  auto state = export_snapshot(*model);
  state.items.push_back(
      {1, PlacementKind::Pin, 1, true, rust::String("HTTPS://EXAMPLE.TEST")});
  const auto limits = bridge_limits();
  const auto exceed = [](auto& records, size_t limit) {
    while (records.size() <= limit)
      records.push_back({});
  };
  for (int field = 0; field < 3; ++field) {
    auto oversized = state;
    if (field == 0)
      exceed(oversized.spaces, limits.spaces);
    else if (field == 1)
      exceed(oversized.items, limits.items);
    else
      exceed(oversized.windows, limits.windows);
    if (CanonicalizeUrls(oversized) ||
        std::string(oversized.items[0].canonical_url) !=
            "HTTPS://EXAMPLE.TEST") {
      return false;  // Reject counts before traversing/canonicalizing items.
    }
  }
  if (!CanonicalizeUrls(state) ||
      std::string(state.items[0].canonical_url) != "https://example.test/")
    return false;
  state.items[0].has_url = false;
  if (CanonicalizeUrls(state) || state.items[0].canonical_url.empty())
    return false;
  state.items[0].canonical_url = "";
  return CanonicalizeUrls(state);
}

bool CheckMetadataRecords() {
  using namespace myarc::foundation;
  using myarc::internal::DecodeWorkspaceMetadata;
  using myarc::internal::EncodeWorkspaceMetadata;
  auto model = new_workspace();
  // Exercise exact u64 counters/IDs beyond JSON's safe double range.
  auto state = export_snapshot(*model);
  const uint64_t item_id = (uint64_t{1} << 53) + 17;
  state.items.push_back({item_id, PlacementKind::Favorite, 1, true,
                         rust::String("https://example.test/\xc3\xa9")});
  state.next_item_id = std::numeric_limits<uint64_t>::max();
  state.windows[0].selected_item_id = item_id;
  if (!restore_snapshot(*model, state).ok)
    return false;
  const auto encoded = EncodeWorkspaceMetadata(state);
  if (!encoded)
    return false;
  auto decoded = DecodeWorkspaceMetadata(*encoded);
  if (!decoded.snapshot || !decoded.error.empty() ||
      decoded.snapshot->next_item_id != state.next_item_id ||
      decoded.snapshot->items[0].id != item_id ||
      !restore_snapshot(*model, std::move(*decoded.snapshot)).ok) {
    std::cerr << "Metadata round trip failed: " << decoded.error << '\n';
    return false;
  }
  auto rejects = [](const base::DictValue& root) {
    const auto json = base::WriteJson(root);
    if (!json)
      return false;
    auto result = DecodeWorkspaceMetadata(*json);
    const bool rejected = !result.snapshot && !result.error.empty();
    if (!rejected) {
      std::cerr << "Invalid metadata fixture accepted: " << *json << '\n';
      if (result.snapshot && !result.snapshot->items.empty()) {
        std::cerr << "Decoded URL: "
                  << std::string(result.snapshot->items[0].canonical_url)
                  << '\n';
      }
    }
    return rejected;
  };
  auto root = base::JSONReader::ReadDict(*encoded, base::JSON_PARSE_RFC);
  if (!root)
    return false;
  for (const auto& [field, limit] :
       {std::pair{"spaces", bridge_limits().spaces},
        std::pair{"items", bridge_limits().items},
        std::pair{"windows", bridge_limits().windows}}) {
    auto oversized = root->Clone();
    auto* records = oversized.FindList(field);
    while (records->size() <= limit)
      records->Append(base::DictValue());
    if (!rejects(oversized))
      return false;
  }
  // Raw invalid UTF-8 must fail before construction of any rust::String.
  for (const auto* text : {"Everyday", "https://example.test/"}) {
    for (const auto* invalid_utf8 : {"\xff", "\xc3\x28"}) {
      auto invalid_json = *encoded;
      const auto position = invalid_json.find(text);
      if (position == std::string::npos) {
        std::cerr << "Missing UTF-8 fixture text: " << text << '\n';
        return false;
      }
      invalid_json.replace(position, std::string(text).size(), invalid_utf8);
      const auto invalid = DecodeWorkspaceMetadata(invalid_json);
      if (invalid.snapshot || invalid.error.empty()) {
        std::cerr << "Invalid UTF-8 fixture accepted\n";
        return false;
      }
    }
  }
  auto* spaces = root->FindList("spaces");
  (*spaces)[0].GetDict().Set("name",
                             std::string(bridge_limits().name_bytes + 1, 'x'));
  if (!rejects(*root))
    return false;
  (*spaces)[0].GetDict().Set("name", "Everyday");
  root->Set("version", 999);
  if (!rejects(*root))
    return false;
  root->Set("version", static_cast<int>(bridge_limits().version));
  // A newer build's optional keys, at the root or in a record, are ignored.
  {
    auto future = root->Clone();
    future.Set("future_field", true);
    (*future.FindList("spaces"))[0].GetDict().Set("future_field", 1);
    (*future.FindList("items"))[0].GetDict().Set("future_field", "x");
    (*future.FindList("windows"))[0].GetDict().Set("future_field", false);
    const auto json = base::WriteJson(future);
    auto loaded = json ? DecodeWorkspaceMetadata(*json)
                       : myarc::internal::MetadataResult{};
    if (!loaded.snapshot || !loaded.error.empty() ||
        loaded.snapshot->items[0].id != item_id ||
        !restore_snapshot(*new_workspace(), std::move(*loaded.snapshot)).ok) {
      std::cerr << "Unknown metadata keys rejected: " << loaded.error << '\n';
      return false;
    }
  }
  // Known optional keys still need their type.
  (*root->FindList("items"))[0].GetDict().Set("title", 7);
  if (!rejects(*root))
    return false;
  (*root->FindList("items"))[0].GetDict().Remove("title");
  root->Set("next_item_id", 12);  // Numeric IDs must be rejected.
  if (!rejects(*root))
    return false;
  root->Set("next_item_id", "18446744073709551616");  // u64 overflow.
  if (!rejects(*root))
    return false;
  root->Set("next_item_id", "01");
  if (!rejects(*root))
    return false;
  root->Set("next_item_id", "18446744073709551615");
  auto* items = root->FindList("items");
  (*items)[0].GetDict().Set("canonical_url",
                            std::string(bridge_limits().url_bytes + 1, 'x'));
  if (!rejects(*root))
    return false;
  for (const auto* bad_url : {"https://:80/", "https://user:pass@example.test/",
                              "javascript:alert(1)", "https://[broken/"}) {
    (*items)[0].GetDict().Set("canonical_url", bad_url);
    if (!rejects(*root))
      return false;
  }
  // Follow Chromium canonicalization rather than inventing DNS-name policy.
  for (const auto& [input, expected] :
       {std::pair{"HTTPS://EXAMPLE.TEST", "https://example.test/"},
        std::pair{"https://bad host.test/", "https://bad%20host.test/"}}) {
    (*items)[0].GetDict().Set("canonical_url", input);
    const auto canonical_json = base::WriteJson(*root);
    auto canonical = canonical_json ? DecodeWorkspaceMetadata(*canonical_json)
                                    : myarc::internal::MetadataResult{};
    if (!canonical.snapshot ||
        std::string(canonical.snapshot->items[0].canonical_url) != expected) {
      return false;
    }
  }
  (*items)[0].GetDict().Set("canonical_url", "https://example.test/");
  (*items)[0].GetDict().Set("placement", 77);
  if (!rejects(*root))
    return false;
  (*items)[0].GetDict().Set("placement", 2);
  (*items)[0].GetDict().Set("has_url", false);
  if (!rejects(*root))
    return false;
  (*items)[0].GetDict().Set("has_url", true);
  for (size_t i = items->size(); i <= bridge_limits().items; ++i) {
    items->Append(base::DictValue());
  }
  if (!rejects(*root))
    return false;
  auto malformed = DecodeWorkspaceMetadata("{broken");
  auto oversized =
      DecodeWorkspaceMetadata(std::string(20 * 1024 * 1024 + 1, ' '));
  auto deep = DecodeWorkspaceMetadata("[[[[[[[[[[]]]]]]]]]]");
  if (malformed.snapshot || malformed.error.empty() || oversized.snapshot ||
      oversized.error.empty() || deep.snapshot || deep.error.empty()) {
    return false;
  }
  // Syntactically valid records still need Rust semantic validation.
  state.windows[0].selected_item_id = 42;
  const auto semantically_invalid = EncodeWorkspaceMetadata(state);
  if (!semantically_invalid)
    return false;
  decoded = DecodeWorkspaceMetadata(*semantically_invalid);
  return decoded.snapshot &&
         !restore_snapshot(*model, std::move(*decoded.snapshot)).ok &&
         sidebar_snapshot(*model, 1).selected_item_id == item_id;
}

// Space 1 is not special: after it is deleted the sidebar, selection and
// rename follow the remaining Space, and the last Space cannot be deleted.
// A Space's icon survives the bridge, the metadata file and restore, and a
// bad icon fails without changing the stored one.
bool WriteSnapshot(const base::FilePath& path,
                   const myarc::foundation::StateSnapshot& state) {
  const auto json = myarc::internal::EncodeWorkspaceMetadata(state);
  const std::string text = path.AsUTF8Unsafe();
  return json && myarc::foundation::write_workspace_file(
                     rust::Str(text.data(), text.size()),
                     rust::Slice<const uint8_t>(
                         reinterpret_cast<const uint8_t*>(json->data()),
                         json->size()))
                     .empty();
}

// A damaged or missing file falls back to the backup; a file from a newer
// build and a damaged file without a good backup stay as they are.
bool CheckWorkspaceFileFallback() {
  using namespace myarc::foundation;
  using myarc::internal::ReadWorkspaceMetadata;
  base::ScopedTempDir dir;
  if (!dir.CreateUniqueTempDir())
    return false;
  const auto path = dir.GetPath().AppendASCII("myarc-workspace-v1.json");
  const auto backup = path.AddExtensionASCII("bak");
  const auto aside = path.AddExtensionASCII("corrupt");
  auto name = [](const myarc::internal::MetadataResult& result) {
    return result.snapshot ? std::string(result.snapshot->spaces[0].name)
                           : std::string();
  };
  const auto first_run = ReadWorkspaceMetadata(path);
  if (first_run.snapshot || !first_run.error.empty())
    return false;
  auto model = new_workspace();
  if (!rename_space(*model, 1, "Good").ok ||
      !WriteSnapshot(path, export_snapshot(*model)) ||
      !rename_space(*model, 1, "Newer").ok ||
      !WriteSnapshot(path, export_snapshot(*model))) {
    return false;
  }
  const auto newest = ReadWorkspaceMetadata(path);
  if (name(newest) != "Newer" || newest.from_backup)
    return false;
  // A torn newest generation: the backup loads, the torn file moves aside.
  if (!base::WriteFile(path, R"({"version":1,"spa)"))
    return false;
  const auto torn = ReadWorkspaceMetadata(path);
  std::string kept;
  if (name(torn) != "Good" || !torn.from_backup || base::PathExists(path) ||
      !base::ReadFileToString(aside, &kept) || kept != R"({"version":1,"spa)") {
    std::cerr << "Torn file fallback failed: " << torn.error << '\n';
    return false;
  }
  // With the file gone, as after a kill right after that move, the backup
  // loads again.
  const auto missing = ReadWorkspaceMetadata(path);
  if (name(missing) != "Good" || !missing.from_backup)
    return false;
  // A newer build's file is not damaged: no fallback, and it stays.
  if (!base::WriteFile(path, R"({"version":99})"))
    return false;
  const auto newer = ReadWorkspaceMetadata(path);
  if (newer.snapshot || newer.damaged || newer.error.empty() ||
      !base::PathExists(path)) {
    return false;
  }
  // Syntactically valid JSON with logically invalid workspace state falls back
  // to the good backup instead of failing after selection.
  auto bad_state = export_snapshot(*model);
  bad_state.windows[0].selected_item_id = 42;
  const auto bad_json = myarc::internal::EncodeWorkspaceMetadata(bad_state);
  if (!bad_json || !base::WriteFile(path, *bad_json))
    return false;
  const auto logical_corrupt = ReadWorkspaceMetadata(path);
  if (name(logical_corrupt) != "Good" || !logical_corrupt.from_backup) {
    std::cerr << "Logically corrupt JSON fallback failed: "
              << logical_corrupt.error << '\n';
    return false;
  }
  // Damaged with a damaged backup: an error, and both files stay.
  if (!base::WriteFile(path, "{broken") || !base::WriteFile(backup, "{"))
    return false;
  const auto both = ReadWorkspaceMetadata(path);
  return !both.snapshot && both.damaged && !both.error.empty() &&
         base::PathExists(path) && base::PathExists(backup);
}

// Times encoding and writing a workspace near the item limit, as each save
// does on the UI thread.
bool MeasureWorkspaceSave() {
  using namespace myarc::foundation;
  base::ScopedTempDir dir;
  if (!dir.CreateUniqueTempDir())
    return false;
  const auto path = dir.GetPath().AppendASCII("myarc-workspace-v1.json");
  auto model = new_workspace();
  constexpr int kItems = 1000;
  for (int i = 0; i < kItems; ++i) {
    const auto item = add_temporary_item(*model, 1);
    const std::string n = base::NumberToString(i);
    if (!item.ok ||
        !set_placement(*model, item.id, PlacementKind::Pin, 1, true,
                       "https://example.test/synthetic/page/" + n +
                           "?source=durability-check")
             .ok ||
        !set_title(*model, item.id, "Synthetic page number " + n).ok) {
      return false;
    }
  }
  std::vector<int64_t> micros;
  for (int i = 0; i < 50; ++i) {
    const base::ElapsedTimer timer;
    if (!WriteSnapshot(path, export_snapshot(*model)))
      return false;
    micros.push_back(timer.Elapsed().InMicroseconds());
  }
  std::sort(micros.begin(), micros.end());
  std::optional<int64_t> bytes = base::GetFileSize(path);
  std::cout << "Workspace save of " << kItems << " Pins, " << bytes.value_or(0)
            << " bytes: median " << micros[micros.size() / 2] << " us, max "
            << micros.back() << " us\n";
  return true;
}

bool CheckSpaceIcons() {
  using namespace myarc::foundation;
  using myarc::internal::DecodeWorkspaceMetadata;
  using myarc::internal::EncodeWorkspaceMetadata;
  const auto icon_of = [](const Workspace& model, uint64_t id) {
    for (const auto& space : sidebar_snapshot(model, 1).spaces) {
      if (space.id == id) {
        return std::pair{space.icon_kind, std::string(space.icon)};
      }
    }
    return std::pair{SpaceIconKind::Unset, std::string("missing")};
  };
  const std::string books = "\xf0\x9f\x93\x9a";
  auto model = new_workspace();
  auto space =
      create_styled_space(*model, "Reading", SpaceIconKind::Emoji, books, {});
  if (!space.ok ||
      icon_of(*model, space.id) != std::pair{SpaceIconKind::Emoji, books} ||
      create_styled_space(*model, "Bad", SpaceIconKind::Unset, books, {}).ok ||
      create_styled_space(*model, "Bad", SpaceIconKind::Emoji, "a", {}).ok ||
      icon_of(*model, 1) != std::pair{SpaceIconKind::Unset, std::string()}) {
    return false;
  }
  auto named =
      set_space_icon(*model, space.id, SpaceIconKind::Named, "book-open");
  auto same =
      set_space_icon(*model, space.id, SpaceIconKind::Named, "book-open");
  if (!named.ok || named.id != 1 || !same.ok || same.id != 0 ||
      set_space_icon(*model, space.id, SpaceIconKind::Named,
                     std::string(bridge_limits().icon_bytes + 1, 'a'))
          .ok ||
      set_space_icon(*model, space.id, SpaceIconKind::Named, "Book").ok ||
      icon_of(*model, space.id) !=
          std::pair{SpaceIconKind::Named, std::string("book-open")}) {
    return false;
  }
  const auto encoded = EncodeWorkspaceMetadata(export_snapshot(*model));
  if (!encoded) {
    return false;
  }
  auto decoded = DecodeWorkspaceMetadata(*encoded);
  auto restored = new_workspace();
  if (!decoded.snapshot ||
      !restore_snapshot(*restored, std::move(*decoded.snapshot)).ok ||
      icon_of(*restored, space.id) !=
          std::pair{SpaceIconKind::Named, std::string("book-open")} ||
      icon_of(*restored, 1) != std::pair{SpaceIconKind::Unset, std::string()}) {
    std::cerr << "Space icon round trip failed: " << decoded.error << '\n';
    return false;
  }
  // Unset restores the default glyph and leaves no icon keys in the file.
  if (!set_space_icon(*restored, space.id, SpaceIconKind::Unset, "").ok ||
      icon_of(*restored, space.id) !=
          std::pair{SpaceIconKind::Unset, std::string()}) {
    return false;
  }
  const auto cleared = EncodeWorkspaceMetadata(export_snapshot(*restored));
  return cleared && cleared->find("icon_kind") == std::string::npos;
}

// The agent Space is created once with the bot icon, leaves the window's
// Space alone, and keeps its mark through the metadata file and restore.
// Files without the key load with no agent Space.
bool CheckAgentSpace() {
  using namespace myarc::foundation;
  using myarc::internal::DecodeWorkspaceMetadata;
  using myarc::internal::EncodeWorkspaceMetadata;
  const auto agent_of = [](const Workspace& model) {
    std::optional<SpaceRecord> found;
    for (auto& space : sidebar_snapshot(model, 1).spaces) {
      if (space.agent) {
        found = std::move(space);
      }
    }
    return found;
  };
  auto model = new_workspace();
  const auto plain = EncodeWorkspaceMetadata(export_snapshot(*model));
  auto agent = ensure_agent_space(*model);
  auto again = ensure_agent_space(*model);
  auto space = agent_of(*model);
  if (!plain || plain->find("\"agent\"") != std::string::npos || !agent.ok ||
      !again.ok || again.id != agent.id || !space || space->id != agent.id ||
      std::string(space->name) != "Agent" ||
      space->icon_kind != SpaceIconKind::Named ||
      std::string(space->icon) != "bot" ||
      sidebar_snapshot(*model, 1).current_space.id != 1) {
    return false;
  }
  if (!rename_space(*model, agent.id, "Robots").ok) {
    return false;
  }
  const auto encoded = EncodeWorkspaceMetadata(export_snapshot(*model));
  if (!encoded) {
    return false;
  }
  auto decoded = DecodeWorkspaceMetadata(*encoded);
  auto restored = new_workspace();
  if (!decoded.snapshot ||
      !restore_snapshot(*restored, std::move(*decoded.snapshot)).ok ||
      !(space = agent_of(*restored)) || space->id != agent.id ||
      std::string(space->name) != "Robots" ||
      ensure_agent_space(*restored).id != agent.id) {
    std::cerr << "Agent Space round trip failed: " << decoded.error << '\n';
    return false;
  }
  decoded = DecodeWorkspaceMetadata(*plain);
  restored = new_workspace();
  return decoded.snapshot &&
         restore_snapshot(*restored, std::move(*decoded.snapshot)).ok &&
         !agent_of(*restored);
}

// A Space's theme survives the bridge, the metadata file and restore. A bad
// theme fails without changing the stored one, and one in the file reads as
// none.
bool CheckSpaceThemes() {
  using namespace myarc::foundation;
  using myarc::internal::DecodeWorkspaceMetadata;
  using myarc::internal::EncodeWorkspaceMetadata;
  const auto theme_of = [](const Workspace& model, uint64_t id) {
    for (const auto& space : sidebar_snapshot(model, 1).spaces) {
      if (space.id == id) {
        return std::tuple{space.theme.set, space.theme.color,
                          space.theme.opacity};
      }
    }
    return std::tuple{true, uint32_t{0xFFFFFFFF}, uint8_t{0}};
  };
  const auto extras_of = [](const Workspace& model, uint64_t id) {
    for (const auto& space : sidebar_snapshot(model, 1).spaces) {
      if (space.id == id) {
        return std::tuple{space.theme.color_2_set, space.theme.color_2,
                          space.theme.grain, space.theme.angle_set,
                          space.theme.angle};
      }
    }
    return std::tuple{true, uint32_t{0xFFFFFFFF}, uint8_t{0}, true,
                      uint16_t{0}};
  };
  const auto no_extras =
      std::tuple{false, 0u, uint8_t{0}, false, uint16_t{0}};
  const SpaceThemeRecord pink{true, 0xF29BBB, 60};
  auto model = new_workspace();
  auto space =
      create_styled_space(*model, "Pink", SpaceIconKind::Unset, "", pink);
  if (!space.ok ||
      theme_of(*model, space.id) != std::tuple{true, 0xF29BBBu, uint8_t{60}} ||
      create_styled_space(*model, "Bad", SpaceIconKind::Unset, "",
                          {true, 0x1000000, 50})
          .ok ||
      theme_of(*model, 1) != std::tuple{false, 0u, uint8_t{0}}) {
    return false;
  }
  auto blue = set_space_theme(*model, 1, {true, 0x6DBAD9, 100});
  auto same = set_space_theme(*model, 1, {true, 0x6DBAD9, 100});
  if (!blue.ok || blue.id != 1 || !same.ok || same.id != 0 ||
      set_space_theme(*model, 1, {true, 0x6DBAD9, 101}).ok ||
      theme_of(*model, 1) != std::tuple{true, 0x6DBAD9u, uint8_t{100}}) {
    return false;
  }
  // A second gradient stop, grain and angle persist, and a bad one changes
  // nothing.
  const auto graded =
      set_space_theme(*model, 1,
                      {true, 0x6DBAD9, 100, true, 0x2B2F5E, 35, true, 135});
  if (!graded.ok ||
      extras_of(*model, 1) !=
          std::tuple{true, 0x2B2F5Eu, uint8_t{35}, true, uint16_t{135}} ||
      set_space_theme(*model, 1,
                      {true, 0x6DBAD9, 100, true, 0x1000000, 0, false, 0})
          .ok ||
      set_space_theme(*model, 1,
                      {true, 0x6DBAD9, 100, false, 0, 101, false, 0})
          .ok ||
      set_space_theme(*model, 1,
                      {true, 0x6DBAD9, 100, true, 0x2B2F5E, 35, true, 360})
          .ok ||
      extras_of(*model, 1) !=
          std::tuple{true, 0x2B2F5Eu, uint8_t{35}, true, uint16_t{135}}) {
    return false;
  }
  const auto encoded = EncodeWorkspaceMetadata(export_snapshot(*model));
  if (!encoded) {
    return false;
  }
  auto decoded = DecodeWorkspaceMetadata(*encoded);
  auto restored = new_workspace();
  if (!decoded.snapshot ||
      !restore_snapshot(*restored, std::move(*decoded.snapshot)).ok ||
      theme_of(*restored, space.id) !=
          std::tuple{true, 0xF29BBBu, uint8_t{60}} ||
      theme_of(*restored, 1) != std::tuple{true, 0x6DBAD9u, uint8_t{100}} ||
      extras_of(*restored, space.id) != no_extras ||
      extras_of(*restored, 1) !=
          std::tuple{true, 0x2B2F5Eu, uint8_t{35}, true, uint16_t{135}}) {
    std::cerr << "Space theme round trip failed: " << decoded.error << '\n';
    return false;
  }
  // Unset restores the default tint and leaves no theme keys in the file.
  if (!set_space_theme(*restored, 1, {}).ok ||
      !set_space_theme(*restored, space.id, {}).ok ||
      extras_of(*restored, 1) != no_extras ||
      theme_of(*restored, space.id) != std::tuple{false, 0u, uint8_t{0}}) {
    return false;
  }
  const auto cleared = EncodeWorkspaceMetadata(export_snapshot(*restored));
  if (!cleared || cleared->find("theme_") != std::string::npos) {
    return false;
  }
  // A bad theme reads as none and leaves the rest of the file.
  std::string damaged = *encoded;
  const size_t at = damaged.find("\"theme_opacity\":60");
  if (at == std::string::npos) {
    return false;
  }
  damaged.replace(at, 18, "\"theme_opacity\":160");
  auto bad = DecodeWorkspaceMetadata(damaged);
  auto loaded = new_workspace();
  return bad.snapshot &&
         restore_snapshot(*loaded, std::move(*bad.snapshot)).ok &&
         theme_of(*loaded, space.id) == std::tuple{false, 0u, uint8_t{0}} &&
         theme_of(*loaded, 1) == std::tuple{true, 0x6DBAD9u, uint8_t{100}};
}

// A theme's second colour drives the gradient's end stop, whatever the
// appearance, and the grain tile is the cached 128 pixel noise.
bool CheckSpaceGradient() {
  const myarc::SpaceTheme flat{SkColorSetRGB(0x2B, 0x2F, 0x5E), 70};
  const myarc::SpaceTheme graded{SkColorSetRGB(0x2B, 0x2F, 0x5E), 70,
                                 SkColorSetRGB(0xC6, 0x5C, 0x7A), 35};
  for (const bool dark : {true, false}) {
    const myarc::SidebarTint one = myarc::GetSidebarTint(dark, flat, true);
    const myarc::SidebarTint two = myarc::GetSidebarTint(dark, graded, true);
    if (one.start == one.end || two.start == two.end ||
        two.start != one.start || two.end == one.end) {
      std::cerr << "Space gradient stops wrong\n";
      return false;
    }
  }
  const SkBitmap& tile = myarc::SidebarGrainTile(true);
  if (tile.width() != 128 || tile.height() != 128 || tile.drawsNothing()) {
    std::cerr << "Space grain tile wrong\n";
    return false;
  }
  // Without an angle the gradient keeps its corner-to-corner diagonal; with
  // one it turns clockwise from left to right around the view's centre.
  const auto near = [](const gfx::PointF& point, float x, float y) {
    return std::abs(point.x() - x) < 0.01f && std::abs(point.y() - y) < 0.01f;
  };
  const auto diagonal = myarc::GetSidebarGradientEndpoints(std::nullopt);
  if (!near(diagonal.start, 0.0f, 0.0f) || !near(diagonal.end, 1.0f, 1.0f)) {
    std::cerr << "Default gradient ends wrong\n";
    return false;
  }
  const auto right = myarc::GetSidebarGradientEndpoints(0);
  const auto down = myarc::GetSidebarGradientEndpoints(90);
  const auto turned = myarc::GetSidebarGradientEndpoints(45);
  if (!near(right.start, 0.0f, 0.5f) || !near(right.end, 1.0f, 0.5f) ||
      !near(down.start, 0.5f, 0.0f) || !near(down.end, 0.5f, 1.0f) ||
      !near(turned.start, 0.1464f, 0.1464f) ||
      !near(turned.end, 0.8536f, 0.8536f)) {
    std::cerr << "Angled gradient ends wrong\n";
    return false;
  }
  return true;
}

// An unthemed Agent Space tints the sidebar neutral gray rather than Dusk's
// indigo and plum, in both appearances and when solid, and its colour wins
// once set.
bool CheckAgentSpaceTint() {
  constexpr SkColor kDarkSolidStart = SkColorSetARGB(242, 0x1D, 0x1F, 0x24);
  constexpr SkColor kDarkSolidEnd = SkColorSetARGB(242, 0x26, 0x28, 0x2F);
  constexpr SkColor kDarkGlassStart = SkColorSetARGB(217, 0x16, 0x18, 0x1D);
  constexpr SkColor kDarkGlassEnd = SkColorSetARGB(217, 0x20, 0x22, 0x29);
  constexpr SkColor kLightStart = SkColorSetARGB(166, 0xE4, 0xE5, 0xE9);
  constexpr SkColor kLightEnd = SkColorSetARGB(166, 0xEC, 0xEE, 0xF2);
  const auto agent = myarc::SidebarThemeFor(/*agent=*/true, /*has_theme=*/false,
                                           SK_ColorTRANSPARENT, 0);
  const auto plain = myarc::SidebarThemeFor(
      /*agent=*/false, /*has_theme=*/false, SK_ColorTRANSPARENT, 0);
  if (!agent || !agent->agent_default || plain) {
    std::cerr << "Agent Space default tint missing\n";
    return false;
  }
  const auto same = [](const myarc::SidebarTint& tint, SkColor start,
                       SkColor end) {
    return tint.start == start && tint.end == end;
  };
  const myarc::SidebarTint dark = myarc::GetSidebarTint(true, agent, true);
  if (!same(dark, kDarkSolidStart, kDarkSolidEnd) ||
      !same(myarc::GetSidebarTint(true, agent), kDarkGlassStart,
            kDarkGlassEnd) ||
      !same(myarc::GetSidebarTint(false, agent), kLightStart, kLightEnd)) {
    std::cerr << "Agent Space neutral tint wrong\n";
    return false;
  }
  const myarc::SidebarTint dusk =
      myarc::GetSidebarTint(true, std::nullopt, true);
  if (dark.start == dusk.start || dark.end == dusk.end) {
    std::cerr << "Agent Space still shows Dusk\n";
    return false;
  }
  const auto custom = myarc::SidebarThemeFor(
      /*agent=*/true, /*has_theme=*/true, 0xF29BBBu, 60);
  if (!custom || custom->agent_default ||
      myarc::GetSidebarTint(true, custom, true).start == dark.start) {
    std::cerr << "Agent Space custom colour ignored\n";
    return false;
  }
  // A desktop theme's colour paints as it is, in either appearance.
  const std::optional<myarc::SpaceTheme> desktop = myarc::SpaceTheme{
      .color = SkColorSetRGB(0x1E, 0x1E, 0x2E), .opacity = 100, .desktop = true};
  for (const bool is_dark : {false, true}) {
    for (const bool solid : {false, true}) {
      if (!same(myarc::GetSidebarTint(is_dark, desktop, solid), desktop->color,
                desktop->color)) {
        std::cerr << "Desktop theme colour changed\n";
        return false;
      }
    }
  }
  return true;
}

// A fresh Profile's first Space replaces the untouched default Space in one
// call; a renamed default Space stays.
bool CheckFirstSpace() {
  using namespace myarc::foundation;
  auto fresh = new_workspace();
  auto first = create_first_space(*fresh, "Client", SpaceIconKind::Unset, "",
                                  {true, 0x336699, 50});
  if (!first.ok || first.id != 1 ||
      export_snapshot(*fresh).spaces.size() != 1 ||
      std::string(export_snapshot(*fresh).spaces[0].name) != "Client") {
    return false;
  }
  auto renamed = new_workspace();
  if (!rename_space(*renamed, 1, "Mine").ok) {
    return false;
  }
  auto added = create_first_space(*renamed, "Client", SpaceIconKind::Unset, "",
                                  {});
  const auto state = export_snapshot(*renamed);
  return added.ok && added.id == 2 && state.spaces.size() == 2 &&
         std::string(state.spaces[0].name) == "Mine";
}

bool CheckDeleteFirstSpace() {
  using namespace myarc::foundation;
  auto model = new_workspace();
  auto space = create_space(*model, "Second");
  auto item = add_temporary_item(*model, space.id);
  if (!space.ok || !item.ok || !select_space(*model, 1, space.id).ok ||
      !select_item(*model, 1, item.id).ok) {
    return false;
  }
  auto deleted = delete_space(*model, 1, false, 0);
  auto sidebar = sidebar_snapshot(*model, 1);
  if (!deleted.ok || deleted.id != space.id || !sidebar.ok ||
      sidebar.current_space.id != space.id || sidebar.spaces.size() != 1 ||
      sidebar.temporary.size() != 1 || sidebar.selected_item_id != item.id ||
      std::string(current_name(*model)) != "Second") {
    return false;
  }
  auto renamed = rename_space(*model, space.id, "Renamed");
  if (!renamed.ok || std::string(renamed.name) != "Renamed" ||
      std::string(sidebar_snapshot(*model, 1).current_space.name) !=
          "Renamed" ||
      rename_space(*model, 1, "Gone").ok) {
    return false;
  }
  // The last Space gives way to an empty one, which leaves the Profile unused.
  if (workspace_unused(*model)) {
    return false;
  }
  auto last = delete_space(*model, space.id, false, 0);
  return last.ok && last.id != space.id &&
         sidebar_snapshot(*model, 1).current_space.id == last.id &&
         workspace_unused(*model);
}

// Spaces reorder in the snapshot order the footer and Ctrl+1..9 read, and
// unknown IDs fail without changing it.
bool CheckMoveSpace() {
  using namespace myarc::foundation;
  auto model = new_workspace();
  auto second = create_space(*model, "Second");
  auto third = create_space(*model, "Third");
  const auto order = [&model] {
    std::vector<uint64_t> ids;
    for (const auto& space : sidebar_snapshot(*model, 1).spaces) {
      ids.push_back(space.id);
    }
    return ids;
  };
  using Ids = std::vector<uint64_t>;
  if (!second.ok || !third.ok || !move_space_before(*model, third.id, 1).ok ||
      order() != Ids{third.id, 1, second.id} ||
      !move_space_before(*model, third.id, 0).ok ||
      order() != Ids{1, second.id, third.id} ||
      !move_space_before(*model, 1, 1).ok ||
      move_space_before(*model, 99, 0).ok ||
      move_space_before(*model, 1, 99).ok ||
      order() != Ids{1, second.id, third.id}) {
    return false;
  }
  // The Library's drag and Move Left/Right helpers.
  using myarc::library::SpaceDropSlot;
  using myarc::library::SpaceMoveBefore;
  const Ids ids = {1, second.id, third.id};
  if (SpaceDropSlot(1, 3, 0, 264) != 1 || SpaceDropSlot(1, 3, 131, 264) != 1 ||
      SpaceDropSlot(1, 3, 133, 264) != 2 ||
      SpaceDropSlot(1, 3, -140, 264) != 0 ||
      SpaceDropSlot(0, 3, -900, 264) != 0 ||
      SpaceDropSlot(0, 3, 9000, 264) != 2 ||
      SpaceDropSlot(2, 0, 50, 264) != 2 || SpaceMoveBefore(ids, 2, 0) != 1 ||
      SpaceMoveBefore(ids, 0, 1) != third.id ||
      SpaceMoveBefore(ids, 0, 2) != 0 ||
      SpaceMoveBefore(ids, 1, 1) != second.id ||
      SpaceMoveBefore(ids, 3, 0) != 0) {
    return false;
  }
  auto restored = new_workspace();
  return move_space_before(*model, second.id, 1).ok &&
         restore_snapshot(*restored, export_snapshot(*model)).ok &&
         sidebar_snapshot(*restored, 1).spaces[0].id == second.id;
}

// Saved titles survive the JSON codec, untitled records omit the key, files
// without it still load, and an unchanged title reports no change.
bool CheckSavedTitles() {
  using namespace myarc::foundation;
  using myarc::internal::DecodeWorkspaceMetadata;
  using myarc::internal::EncodeWorkspaceMetadata;
  auto model = new_workspace();
  auto item = add_temporary_item(*model, 1);
  if (!item.ok || set_title(*model, item.id, "Temporary").ok ||
      !set_placement(*model, item.id, PlacementKind::Favorite, 1, true,
                     "https://example.test/")
           .ok) {
    return false;
  }
  // Without a title the record keeps the 5 keys older builds require.
  const auto untitled = EncodeWorkspaceMetadata(export_snapshot(*model));
  auto untitled_root =
      untitled ? base::JSONReader::ReadDict(*untitled, base::JSON_PARSE_RFC)
               : std::nullopt;
  auto* untitled_items =
      untitled_root ? untitled_root->FindList("items") : nullptr;
  if (!untitled_items || untitled_items->size() != 1 ||
      (*untitled_items)[0].GetDict().size() != 5 ||
      (*untitled_items)[0].GetDict().contains("title")) {
    return false;
  }
  auto changed = set_title(*model, item.id, "Example");
  auto same = set_title(*model, item.id, "Example");
  if (!changed.ok || changed.id != 1 || !same.ok || same.id != 0)
    return false;
  const auto encoded = EncodeWorkspaceMetadata(export_snapshot(*model));
  auto decoded = encoded ? DecodeWorkspaceMetadata(*encoded)
                         : myarc::internal::MetadataResult{};
  if (!decoded.snapshot ||
      std::string(decoded.snapshot->items[0].title) != "Example") {
    return false;
  }
  auto root = base::JSONReader::ReadDict(*encoded, base::JSON_PARSE_RFC);
  auto* items = root ? root->FindList("items") : nullptr;
  if (!items)
    return false;
  const auto decode = [&root] {
    const auto json = base::WriteJson(*root);
    return json ? DecodeWorkspaceMetadata(*json)
                : myarc::internal::MetadataResult{};
  };
  (*items)[0].GetDict().Remove("title");
  auto legacy = decode();
  if (!legacy.snapshot || !legacy.snapshot->items[0].title.empty() ||
      !restore_snapshot(*model, std::move(*legacy.snapshot)).ok) {
    return false;
  }
  (*items)[0].GetDict().Set("title", 7);
  if (decode().snapshot)
    return false;
  (*items)[0].GetDict().Set("title",
                            std::string(bridge_limits().title_bytes + 1, 'x'));
  return !decode().snapshot;
}

// A temporary item that remembers its page survives the JSON codec and a
// relaunch where no tab matched it; one with nothing to reopen goes.
bool CheckDormantTemporary() {
  using namespace myarc::foundation;
  using myarc::internal::DecodeWorkspaceMetadata;
  using myarc::internal::EncodeWorkspaceMetadata;
  auto model = new_workspace();
  auto kept = add_temporary_item(*model, 1);
  auto blank = add_temporary_item(*model, 1);
  auto saved = add_temporary_item(*model, 1);
  if (!kept.ok || !blank.ok || !saved.ok ||
      !set_placement(*model, saved.id, PlacementKind::Pin, 1, true,
                     "https://example.test/pin")
           .ok ||
      set_temporary_page(*model, saved.id, "https://example.test/", "Pin").ok ||
      set_temporary_page(*model, blank.id, "chrome://newtab/", "New Tab").ok) {
    return false;
  }
  // The full URL is kept, like Chromium's session files. The adapter skips
  // this call when the Profile saves no history.
  constexpr char kPage[] = "https://example.test/a?v=1#t";
  auto changed = set_temporary_page(*model, kept.id, kPage, "Alpha");
  auto same = set_temporary_page(*model, kept.id, kPage, "Alpha");
  if (!changed.ok || changed.id != 1 || !same.ok || same.id != 0)
    return false;
  const auto encoded = EncodeWorkspaceMetadata(export_snapshot(*model));
  auto decoded = encoded ? DecodeWorkspaceMetadata(*encoded)
                         : myarc::internal::MetadataResult{};
  auto relaunched = new_workspace();
  if (!decoded.snapshot ||
      !restore_snapshot(*relaunched, std::move(*decoded.snapshot)).ok ||
      !reconcile_live_items(*relaunched, rust::Slice<const uint64_t>()).ok) {
    return false;
  }
  // A restored tab of that page with a lost binding finds the dormant row.
  const uint64_t live[] = {kept.id};
  if (dormant_temporary_item(*relaunched, 1, "https://example.test/a?v=1",
                             rust::Slice<const uint64_t>()) != kept.id ||
      dormant_temporary_item(*relaunched, 1, "https://example.test/a?v=2",
                             rust::Slice<const uint64_t>()) != 0 ||
      dormant_temporary_item(*relaunched, 1, kPage,
                             rust::Slice<const uint64_t>(live, 1)) != 0) {
    return false;
  }
  const auto temporary = sidebar_snapshot(*relaunched, 1).temporary;
  return temporary.size() == 1 && temporary[0].id == kept.id &&
         temporary[0].has_url &&
         std::string(temporary[0].canonical_url) == kPage &&
         std::string(temporary[0].title) == "Alpha" &&
         sidebar_snapshot(*relaunched, 1).pins.size() == 1;
}

// Archived Tabs survive the JSON codec; an empty archive omits the key so older
// builds still load the file, and a malformed entry is dropped while the rest
// of the file loads. Expired and history-deleted entries go.
bool CheckArchivedTabs() {
  using namespace myarc::foundation;
  using myarc::internal::DecodeWorkspaceMetadata;
  using myarc::internal::EncodeWorkspaceMetadata;
  auto model = new_workspace();
  const auto empty = EncodeWorkspaceMetadata(export_snapshot(*model));
  auto empty_root =
      empty ? base::JSONReader::ReadDict(*empty, base::JSON_PARSE_RFC)
            : std::nullopt;
  if (!empty_root || empty_root->contains("archived"))
    return false;
  auto item = add_temporary_item(*model, 1);
  auto archived = archive_closed_tab(*model, item.id, "https://example.test/",
                                     "Example", 100);
  if (!archived.ok || archived.id != 1)
    return false;
  const auto encoded = EncodeWorkspaceMetadata(export_snapshot(*model));
  auto decoded = encoded ? DecodeWorkspaceMetadata(*encoded)
                         : myarc::internal::MetadataResult{};
  auto restored = new_workspace();
  if (!decoded.snapshot ||
      !restore_snapshot(*restored, std::move(*decoded.snapshot)).ok) {
    return false;
  }
  auto tabs = archived_tabs(*restored, 100);
  if (tabs.size() != 1 || tabs[0].id != item.id || tabs[0].space_id != 1 ||
      std::string(tabs[0].title) != "Example" || tabs[0].archived_secs != 100) {
    return false;
  }
  if (!remove_archived_tab(*restored, item.id).ok ||
      !archived_tabs(*restored, 100).empty() ||
      remove_archived_tab(*restored, item.id).ok) {
    return false;
  }
  auto root = base::JSONReader::ReadDict(*encoded, base::JSON_PARSE_RFC);
  auto* list = root ? root->FindList("archived") : nullptr;
  if (!list || list->size() != 1)
    return false;
  base::DictValue good = (*list)[0].GetDict().Clone();
  (*list)[0].GetDict().Set("url", "javascript:alert(1)");
  base::DictValue malformed;
  malformed.Set("id", "x");
  list->Append(std::move(malformed));
  list->Append(std::move(good));
  const auto bad = base::WriteJson(*root);
  auto lenient = bad ? DecodeWorkspaceMetadata(*bad)
                     : myarc::internal::MetadataResult{};
  if (!lenient.snapshot || lenient.snapshot->archived.size() != 1 ||
      lenient.snapshot->archived[0].id != item.id) {
    return false;
  }
  if (!restore_snapshot(*restored, std::move(*lenient.snapshot)).ok ||
      prune_archived_tabs(*restored, 100).id != 0 ||
      forget_archived_tabs(*restored, {}, true, 0, 99).id != 0) {
    return false;
  }
  rust::Vec<rust::String> urls;
  urls.push_back("https://example.test/");
  if (forget_archived_tabs(*restored, std::move(urls), false, 0, 0).id != 1 ||
      !archived_tabs(*restored, 100).empty()) {
    return false;
  }
  auto expiring = add_temporary_item(*model, 1);
  archive_closed_tab(*model, expiring.id, "https://example.test/b", "", 0);
  return prune_archived_tabs(*model, 100 + 31 * 24 * 60 * 60).id == 2;
}

// Auto Archive's browser-open clock and view times survive the JSON codec, so
// a restart neither resets nor expires them, and an idle item is due after 12
// hours of passes. Bad clock or view values read as unrecorded.
bool CheckAutoArchive() {
  using namespace myarc::foundation;
  using myarc::internal::DecodeWorkspaceMetadata;
  using myarc::internal::EncodeWorkspaceMetadata;
  constexpr uint64_t kPass = 5 * 60;
  constexpr uint64_t kHalfDay = 12 * 60 * 60;
  auto model = new_workspace();
  auto item = add_temporary_item(*model, 1);
  const uint64_t ids[] = {item.id};
  const rust::Slice<const uint64_t> closable(ids, 1);
  auto first = auto_archive(*model, {}, closable, {}, 0);
  auto second = auto_archive(*model, {}, closable, {}, kPass);
  if (!item.ok || !first.changed || !first.due.empty() || !second.changed)
    return false;
  const auto encoded = EncodeWorkspaceMetadata(export_snapshot(*model));
  auto decoded = encoded ? DecodeWorkspaceMetadata(*encoded)
                         : myarc::internal::MetadataResult{};
  auto restored = new_workspace();
  if (!decoded.snapshot || decoded.snapshot->open_secs != 1 + kPass ||
      decoded.snapshot->items.size() != 1 ||
      decoded.snapshot->items[0].last_viewed_secs != 1 ||
      !restore_snapshot(*restored, std::move(*decoded.snapshot)).ok) {
    return false;
  }
  // The first pass after a restart adds nothing for the time it was closed.
  for (uint64_t open = kPass; open < kHalfDay; open += kPass) {
    if (!auto_archive(*restored, {}, closable, {}, open == kPass ? 0 : kPass)
             .due.empty()) {
      return false;
    }
  }
  auto due = auto_archive(*restored, {}, closable, {}, kPass);
  if (due.due.size() != 1 || due.due[0] != item.id)
    return false;
  // A malformed clock or view time does not fail the file: each reads as
  // zero, and the next pass restamps.
  auto root = base::JSONReader::ReadDict(*encoded, base::JSON_PARSE_RFC);
  auto* items = root ? root->FindList("items") : nullptr;
  if (!items || items->size() != 1 ||
      !(*items)[0].GetDict().contains("viewed_secs") ||
      !root->contains("open_secs")) {
    return false;
  }
  (*items)[0].GetDict().Set("viewed_secs", "-1");
  root->Set("open_secs", "x");
  const auto bad = base::WriteJson(*root);
  const auto lenient = bad ? DecodeWorkspaceMetadata(*bad)
                           : myarc::internal::MetadataResult{};
  return lenient.snapshot && lenient.snapshot->open_secs == 0 &&
         lenient.snapshot->items.size() == 1 &&
         lenient.snapshot->items[0].last_viewed_secs == 0;
}

// Folders, their Pins' order and their closed state survive the JSON codec
// and a restore. Files from before folders, and a damaged folder, load with
// the Pins ungrouped.
bool CheckFolders() {
  using namespace myarc::foundation;
  using myarc::internal::DecodeWorkspaceMetadata;
  using myarc::internal::EncodeWorkspaceMetadata;
  auto model = new_workspace();
  const auto plain = EncodeWorkspaceMetadata(export_snapshot(*model));
  auto plain_root = plain ? base::JSONReader::ReadDict(*plain,
                                                       base::JSON_PARSE_RFC)
                          : std::nullopt;
  if (!plain_root || plain_root->contains("folders"))
    return false;
  auto folder = create_folder(*model, 1, "Reading");
  std::vector<uint64_t> pins;
  for (const char* url : {"https://a.test/", "https://b.test/"}) {
    auto item = add_temporary_item(*model, 1);
    if (!item.ok ||
        !set_placement(*model, item.id, PlacementKind::Pin, 1, true, url).ok ||
        !move_pin_to_folder(*model, item.id, folder.id, pins.empty() ? 0 : pins[0])
             .ok) {
      return false;
    }
    pins.push_back(item.id);
  }
  if (!folder.ok || set_folder_open(*model, folder.id, false).id != 1 ||
      set_folder_open(*model, folder.id, false).id != 0) {
    return false;
  }
  const auto encoded = EncodeWorkspaceMetadata(export_snapshot(*model));
  auto decoded = encoded ? DecodeWorkspaceMetadata(*encoded)
                         : myarc::internal::MetadataResult{};
  auto restored = new_workspace();
  if (!decoded.snapshot ||
      !restore_snapshot(*restored, std::move(*decoded.snapshot)).ok) {
    return false;
  }
  auto sidebar = sidebar_snapshot(*restored, 1);
  if (!sidebar.ok || sidebar.folders.size() != 1 ||
      sidebar.folders[0].name != "Reading" || sidebar.folders[0].open ||
      sidebar.folders[0].items.size() != 2 ||
      sidebar.folders[0].items[0] != pins[1] ||
      sidebar.folders[0].items[1] != pins[0] || sidebar.pins.size() != 2) {
    return false;
  }
  // A damaged folder is dropped and its Pins load ungrouped.
  auto root = base::JSONReader::ReadDict(*encoded, base::JSON_PARSE_RFC);
  auto* folders = root ? root->FindList("folders") : nullptr;
  if (!folders || folders->size() != 1)
    return false;
  (*folders)[0].GetDict().Set("space_id", "x");
  const auto bad = base::WriteJson(*root);
  auto lenient = bad ? DecodeWorkspaceMetadata(*bad)
                     : myarc::internal::MetadataResult{};
  auto fallback = new_workspace();
  if (!lenient.snapshot || !lenient.snapshot->folders.empty() ||
      !restore_snapshot(*fallback, std::move(*lenient.snapshot)).ok ||
      sidebar_snapshot(*fallback, 1).pins.size() != 2) {
    return false;
  }
  // Deleting the folder deletes and archives its Pins.
  auto deleted = delete_folder(*restored, folder.id, true, 100);
  if (!deleted.ok || deleted.id != 2 ||
      !sidebar_snapshot(*restored, 1).pins.empty() ||
      archived_tabs(*restored, 100).size() != 2) {
    return false;
  }
  // Nested folders: create_folder_in, move_folder, cycle rejection, JSON
  // round-trip with parent_id, and recursive delete.
  auto nested_model = new_workspace();
  auto parent = create_folder(*nested_model, 1, "Parent");
  auto child = create_folder_in(*nested_model, 1, parent.id, "Child");
  auto sub_pin = add_temporary_item(*nested_model, 1);
  if (!parent.ok || !child.ok || !sub_pin.ok ||
      !set_placement(*nested_model, sub_pin.id, PlacementKind::Pin, 1, true,
                     "https://sub.test/")
           .ok ||
      !move_pin_to_folder(*nested_model, sub_pin.id, child.id, 0).ok) {
    return false;
  }
  if (move_folder(*nested_model, parent.id, child.id, 0).ok) {
    return false;
  }
  const auto nested_json =
      EncodeWorkspaceMetadata(export_snapshot(*nested_model));
  auto nested_decoded = nested_json ? DecodeWorkspaceMetadata(*nested_json)
                                    : myarc::internal::MetadataResult{};
  auto nested_restored = new_workspace();
  if (!nested_decoded.snapshot ||
      !restore_snapshot(*nested_restored, std::move(*nested_decoded.snapshot))
           .ok) {
    return false;
  }
  auto nested_sidebar = sidebar_snapshot(*nested_restored, 1);
  if (!nested_sidebar.ok || nested_sidebar.folders.size() != 2 ||
      nested_sidebar.folders[0].id != parent.id ||
      nested_sidebar.folders[0].parent_id != 0 ||
      nested_sidebar.folders[0].depth != 0 ||
      nested_sidebar.folders[1].id != child.id ||
      nested_sidebar.folders[1].parent_id != parent.id ||
      nested_sidebar.folders[1].depth != 1) {
    return false;
  }
  auto nested_del = delete_folder(*nested_restored, parent.id, true, 200);
  return nested_del.ok && nested_del.id == 1 &&
         sidebar_snapshot(*nested_restored, 1).folders.empty() &&
         sidebar_snapshot(*nested_restored, 1).pins.empty();
}

// A split survives the JSON codec and a restore. Files from before splits,
// and a damaged split, load with both tabs as normal rows, and a split of a
// Pin is refused.
// Direct Sync makes a Profile for one only the main device has: its Spaces keep
// their IDs, the empty Space goes, and nothing goes back until an edit.
bool CheckNewProfile() {
  using namespace myarc::foundation;
  using myarc::internal::EncodeWorkspaceMetadata;
  constexpr char kId[] = "00000000-0000-4000-8000-000000000001";
  constexpr char kFile[] = "myarc-workspace-v1.json";
  base::ScopedTempDir temp;
  if (!temp.CreateUniqueTempDir())
    return false;
  const auto str = [](const std::string& value) {
    return rust::Str(value.data(), value.size());
  };
  const auto bytes = [](const std::string& value) {
    return rust::Slice<const uint8_t>(
        reinterpret_cast<const uint8_t*>(value.data()), value.size());
  };
  const auto text = [](const rust::Vec<uint8_t>& value) {
    return std::string(value.begin(), value.end());
  };
  struct Device {
    base::FilePath dir;
    base::FilePath folder;
    base::FilePath mirror;
  };
  const auto device = [&](std::string_view name) {
    const base::FilePath dir = temp.GetPath().AppendASCII(name);
    const base::FilePath folder = dir.AppendASCII("mirror");
    const base::FilePath mirror = folder.AppendASCII("profiles")
                                      .AppendASCII(kId)
                                      .AppendASCII("workspace.json");
    base::CreateDirectory(mirror.DirName());
    return Device{dir, folder, mirror};
  };
  const auto prepare = [&](const base::FilePath& dir, const Device& device) {
    return prepare_folder_sync(str(dir.AsUTF8Unsafe()),
                               str(device.folder.AsUTF8Unsafe()), kId, false);
  };
  const auto commit = [&](const Device& device, const FolderSyncPlan& plan) {
    return commit_folder_sync(str(device.dir.AsUTF8Unsafe()),
                              str(device.folder.AsUTF8Unsafe()), kId, plan)
        .written;
  };

  // The main device made and deleted Spaces, so its next free ID isn't 2.
  const Device main = device("main");
  auto there = new_workspace();
  clear_quick_start(*there);
  rename_space(*there, 1, "Personal");
  for (int i = 0; i < 10; ++i) {
    create_space(*there, "Space " + base::NumberToString(i));
  }
  for (const auto& space : export_snapshot(*there).spaces) {
    if (space.id > 2)
      delete_space(*there, space.id, false, 0);
  }
  const auto pin = add_temporary_item(*there, 1);
  set_placement(*there, pin.id, PlacementKind::Pin, 1, true,
                "https://pin.test/");
  const auto theirs = EncodeWorkspaceMetadata(export_snapshot(*there));
  if (!theirs || !base::WriteFile(main.dir.AppendASCII(kFile), *theirs))
    return false;
  const auto sent = prepare(main.dir, main);
  if (!sent.ok || !commit(main, sent))
    return false;

  // As WorkspaceService::PrepareDirectSync replaces a workspace.
  const Device made = device("made");
  const base::FilePath staging = made.dir.AppendASCII("replace");
  const auto placeholder =
      EncodeWorkspaceMetadata(export_snapshot(*new_workspace()));
  if (!placeholder || !base::CreateDirectory(staging))
    return false;
  const std::string adopted =
      text(adopt_mirror(bytes(*placeholder), bytes(text(sent.mirror))));
  if (!base::WriteFile(staging.AppendASCII(kFile), adopted) ||
      !base::WriteFile(made.mirror, text(sent.mirror))) {
    return false;
  }
  const auto replaced = prepare(staging, made);
  if (!replaced.ok || text(replaced.mirror) != text(sent.mirror) ||
      !base::WriteFile(made.dir.AppendASCII(kFile),
                       replaced.local.empty() ? adopted
                                              : text(replaced.local)) ||
      !commit(made, replaced)) {
    std::cerr << "A new Profile sends back what it was just given\n";
    return false;
  }
  const auto decoded = myarc::internal::DecodeWorkspaceMetadata(adopted);
  if (!decoded.snapshot || decoded.snapshot->spaces.size() != 2 ||
      decoded.snapshot->spaces[0].id != 1 ||
      std::string(decoded.snapshot->spaces[0].name) != "Personal" ||
      decoded.snapshot->spaces[1].id != 2 ||
      decoded.snapshot->windows.size() != 1 ||
      decoded.snapshot->windows[0].space_id != 1) {
    std::cerr << "A new Profile's Spaces have other IDs than the main one's\n";
    return false;
  }
  // The next sync finds nothing to do, here and there.
  for (const Device* each : {&made, &main}) {
    const auto again = prepare(each->dir, *each);
    if (!again.ok || !again.local.empty() ||
        text(again.mirror) != text(sent.mirror)) {
      std::cerr << "Two devices in sync still send something\n";
      return false;
    }
  }
  return true;
}

// Direct Sync with a main device: its workspace and settings take the place of
// this device's.
bool CheckMainDevice() {
  using namespace myarc::foundation;
  using myarc::internal::DecodeWorkspaceMetadata;
  using myarc::internal::EncodeWorkspaceMetadata;
  const auto bytes = [](const std::string& value) {
    return rust::Slice<const uint8_t>(
        reinterpret_cast<const uint8_t*>(value.data()), value.size());
  };
  const auto pin = [](Workspace& model, uint64_t space, std::string url) {
    const auto item = add_temporary_item(model, space);
    return set_placement(model, item.id, PlacementKind::Pin, space, true, url)
                   .ok
               ? item.id
               : 0;
  };
  const std::string shared = "https://shared.test/";
  // Here: a Space with a stale look, a Pin both have, and one only here.
  auto here = new_workspace();
  rename_space(*here, 1, "Stale");
  set_space_icon(*here, 1, SpaceIconKind::Emoji, "🐢");
  pin(*here, 1, "https://only-here.test/");
  const uint64_t open_pin = pin(*here, 1, shared);
  select_item(*here, 1, open_pin);
  // There: other IDs for the same Pin, another look, and a second Space.
  auto there = new_workspace();
  rename_space(*there, 1, "Main");
  set_space_icon(*there, 1, SpaceIconKind::Emoji, "🚀");
  const uint64_t there_pin = pin(*there, 1, shared);
  const auto second = create_space(*there, "Second");
  pin(*there, second.id, "https://only-there.test/");
  const auto local = EncodeWorkspaceMetadata(export_snapshot(*here));
  const auto mirror = EncodeWorkspaceMetadata(export_snapshot(*there));
  if (!open_pin || !there_pin || open_pin == there_pin || !local || !mirror)
    return false;
  const auto adopted = adopt_mirror(bytes(*local), bytes(*mirror));
  const auto decoded =
      DecodeWorkspaceMetadata(std::string(adopted.begin(), adopted.end()));
  if (!decoded.snapshot) {
    std::cerr << "Adopted workspace can't be read: " << decoded.error << "\n";
    return false;
  }
  const StateSnapshot& state = *decoded.snapshot;
  const auto has = [&](std::string_view url) {
    return std::ranges::any_of(state.items, [&](const auto& item) {
      return std::string(item.canonical_url) == url;
    });
  };
  if (state.spaces.size() != 2 || std::string(state.spaces[0].name) != "Main" ||
      std::string(state.spaces[0].icon) != "🚀" ||
      std::string(state.spaces[1].name) != "Second" ||
      has("https://only-here.test/") || !has("https://only-there.test/") ||
      state.windows.size() != 1 ||
      state.windows[0].selected_item_id != open_pin ||
      std::ranges::none_of(state.items, [&](const auto& item) {
        return item.id == open_pin &&
               std::string(item.canonical_url) == shared;
      })) {
    std::cerr << "The main device's workspace did not replace this one\n";
    return false;
  }
  if (!adopt_mirror(bytes(*local), bytes("{}")).empty())
    return false;
  if (!CheckNewProfile())
    return false;

  // Settings: what the main device has comes, what it lacks goes back to its
  // default, and shortcuts of another OS stay.
  base::ScopedTempDir dir;
  if (!dir.CreateUniqueTempDir())
    return false;
  const auto request = [&](std::string_view device, std::string json) {
    const base::FilePath root = dir.GetPath().AppendASCII(device);
    myarc::DirectSettingsRequest request;
    request.target.folder =
        rust::String(root.AppendASCII("mirror").AsUTF8Unsafe());
    request.target.base_dir =
        rust::String(root.AppendASCII("base").AsUTF8Unsafe());
    request.mirror =
        root.AppendASCII("mirror").AppendASCII("settings.json");
    request.json = std::move(json);
    return request;
  };
  const auto main = myarc::PrepareDirectSettings(request(
      "main", R"({"auto_pip":false,"peek.enabled":null,"show_toolbar":null})"));
  auto other = request("other", R"({"auto_pip":null,"peek.enabled":false,)"
                                R"("shortcuts.linux/find":"unbound",)"
                                R"("show_toolbar":null})");
  other.remote = std::string(main.plan.mirror.begin(), main.plan.mirror.end());
  other.authoritative = true;
  const auto replaced = myarc::PrepareDirectSettings(other);
  const auto changes = base::JSONReader::ReadDict(
      std::string(replaced.plan.local), base::JSON_PARSE_RFC);
  if (!main.plan.ok || !replaced.plan.ok || replaced.unreadable || !changes ||
      changes->size() != 2 || changes->FindBool("auto_pip") != false ||
      !changes->Find("peek.enabled") ||
      !changes->Find("peek.enabled")->is_none()) {
    std::cerr << "The main device's settings did not replace these: "
              << std::string(replaced.plan.error)
              << std::string(replaced.plan.local) << "\n";
    return false;
  }
  other.remote = "junk";
  const auto refused = myarc::PrepareDirectSettings(other);
  return !refused.plan.ok && refused.unreadable && refused.plan.mirror.empty();
}

bool CheckSplits() {
  using namespace myarc::foundation;
  using myarc::internal::DecodeWorkspaceMetadata;
  using myarc::internal::EncodeWorkspaceMetadata;
  auto model = new_workspace();
  auto left = add_temporary_item(*model, 1);
  auto right = add_temporary_item(*model, 1);
  const auto plain = EncodeWorkspaceMetadata(export_snapshot(*model));
  auto plain_root = plain ? base::JSONReader::ReadDict(*plain,
                                                       base::JSON_PARSE_RFC)
                          : std::nullopt;
  if (!left.ok || !right.ok || !plain_root || plain_root->contains("splits"))
    return false;
  if (create_split(*model, left.id, right.id).id != 1 ||
      create_split(*model, left.id, right.id).id != 0) {
    return false;
  }
  const auto encoded = EncodeWorkspaceMetadata(export_snapshot(*model));
  auto decoded = encoded ? DecodeWorkspaceMetadata(*encoded)
                         : myarc::internal::MetadataResult{};
  auto restored = new_workspace();
  if (!decoded.snapshot ||
      !restore_snapshot(*restored, std::move(*decoded.snapshot)).ok) {
    return false;
  }
  auto sidebar = sidebar_snapshot(*restored, 1);
  if (!sidebar.ok || sidebar.splits.size() != 1 ||
      sidebar.splits[0].left != left.id ||
      sidebar.splits[0].right != right.id || sidebar.temporary.size() != 2) {
    return false;
  }
  // A damaged split is dropped and its tabs load as normal rows.
  auto root = base::JSONReader::ReadDict(*encoded, base::JSON_PARSE_RFC);
  auto* splits = root ? root->FindList("splits") : nullptr;
  if (!splits || splits->size() != 1)
    return false;
  (*splits)[0].GetDict().Set("right", "x");
  const auto bad = base::WriteJson(*root);
  auto lenient =
      bad ? DecodeWorkspaceMetadata(*bad) : myarc::internal::MetadataResult{};
  auto fallback = new_workspace();
  if (!lenient.snapshot || !lenient.snapshot->splits.empty() ||
      !restore_snapshot(*fallback, std::move(*lenient.snapshot)).ok ||
      sidebar_snapshot(*fallback, 1).temporary.size() != 2) {
    return false;
  }
  // Separating keeps both tabs; a Pin can't join a split.
  auto separated = separate_split(*restored, right.id);
  if (!separated.ok || separated.id != left.id ||
      !sidebar_snapshot(*restored, 1).splits.empty() ||
      !set_placement(*restored, right.id, PlacementKind::Pin, 1, true,
                     "https://a.test/")
           .ok) {
    return false;
  }
  return !create_split(*restored, left.id, right.id).ok &&
         sidebar_snapshot(*restored, 1).splits.empty();
}

// A Pin's name survives the JSON codec and a restore, files without one load
// with none, and a bad stored name reads as none. A drop into a folder pins a
// Today tab there, and a rejected drop changes nothing.
bool CheckRenameAndDrop() {
  using namespace myarc::foundation;
  using myarc::internal::DecodeWorkspaceMetadata;
  using myarc::internal::EncodeWorkspaceMetadata;
  auto model = new_workspace();
  auto pin = add_temporary_item(*model, 1);
  if (!pin.ok || !set_placement(*model, pin.id, PlacementKind::Pin, 1, true,
                                "https://a.test/")
                      .ok) {
    return false;
  }
  // Items carry no "name" key until renamed, so older builds still read
  // the file.
  const auto plain = EncodeWorkspaceMetadata(export_snapshot(*model));
  auto plain_root =
      plain ? base::JSONReader::ReadDict(*plain, base::JSON_PARSE_RFC)
            : std::nullopt;
  auto* plain_items = plain_root ? plain_root->FindList("items") : nullptr;
  if (!plain_items || plain_items->size() != 1 ||
      (*plain_items)[0].GetDict().contains("name") ||
      (*plain_items)[0].GetDict().contains("unread_badge_mode")) {
    return false;
  }
  if (!set_item_unread_badge_mode(*model, pin.id, UnreadBadgeMode::Dot).ok ||
      rename_item(*model, pin.id, " Team docs ").id != 1 ||
      rename_item(*model, pin.id, "Team docs").id != 0) {
    return false;
  }
  const auto encoded = EncodeWorkspaceMetadata(export_snapshot(*model));
  auto decoded = encoded ? DecodeWorkspaceMetadata(*encoded)
                         : myarc::internal::MetadataResult{};
  auto restored = new_workspace();
  if (!decoded.snapshot ||
      !restore_snapshot(*restored, std::move(*decoded.snapshot)).ok) {
    return false;
  }
  auto sidebar = sidebar_snapshot(*restored, 1);
  if (!sidebar.ok || sidebar.pins.size() != 1 ||
      sidebar.pins[0].name != "Team docs" ||
      sidebar.pins[0].unread_badge_mode != UnreadBadgeMode::Dot) {
    return false;
  }
  auto root = base::JSONReader::ReadDict(*encoded, base::JSON_PARSE_RFC);
  auto* items = root ? root->FindList("items") : nullptr;
  if (!items || items->size() != 1)
    return false;
  (*items)[0].GetDict().Set("name", 7);
  const auto bad = base::WriteJson(*root);
  auto lenient =
      bad ? DecodeWorkspaceMetadata(*bad) : myarc::internal::MetadataResult{};
  if (!lenient.snapshot || lenient.snapshot->items.size() != 1 ||
      !lenient.snapshot->items[0].name.empty()) {
    return false;
  }
  // A Today tab dropped on a folder is pinned into it.
  auto folder = create_folder(*restored, 1, "Reading");
  auto tab = add_temporary_item(*restored, 1);
  if (!folder.ok || !tab.ok ||
      drop_item(*restored, 1, tab.id, DropTargetKind::Folder, folder.id, 0,
                true, "https://b.test/")
              .ok == false) {
    return false;
  }
  sidebar = sidebar_snapshot(*restored, 1);
  if (sidebar.folders.size() != 1 || sidebar.folders[0].items.size() != 1 ||
      sidebar.folders[0].items[0] != tab.id || !sidebar.temporary.empty() ||
      sidebar.row_order.size() != 2) {
    return false;
  }
  // A group lands before the folder's existing Pin, then moves together.
  auto other = add_temporary_item(*restored, 1);
  const uint64_t ids[] = {pin.id, other.id};
  const rust::Slice<const uint64_t> group(ids, 2);
  rust::Vec<rust::String> urls;
  urls.push_back("");
  urls.push_back("https://c.test/");
  if (!other.ok ||
      !move_items_to_folder_at(*restored, folder.id, 0, group, std::move(urls))
           .ok) {
    return false;
  }
  sidebar = sidebar_snapshot(*restored, 1);
  const auto& filed = sidebar.folders[0].items;
  if (filed.size() != 3 || filed[0] != pin.id || filed[1] != other.id ||
      filed[2] != tab.id) {
    return false;
  }
  rust::Vec<rust::String> saved;
  saved.push_back("");
  saved.push_back("");
  if (!move_items_to_placement(*restored, PlacementKind::Temporary, 1, 0,
                               group, std::move(saved))
           .ok) {
    return false;
  }
  sidebar = sidebar_snapshot(*restored, 1);
  if (sidebar.temporary.size() != 2 || sidebar.temporary[0].id != pin.id ||
      sidebar.temporary[1].id != other.id) {
    return false;
  }
  const auto before = EncodeWorkspaceMetadata(export_snapshot(*restored));
  return !drop_item(*restored, 1, tab.id, DropTargetKind::Folder, 99, 0, false,
                    "")
              .ok &&
         EncodeWorkspaceMetadata(export_snapshot(*restored)) == before;
}

// The "Archive tabs after" choice survives the JSON codec, the 12-hour default
// stays unwritten, a bad value reads as the default, and the pass uses the
// choice. Clear Archive empties the archive and the empty archive persists.
bool CheckArchiveTimerAndClear() {
  using namespace myarc::foundation;
  using myarc::internal::DecodeWorkspaceMetadata;
  using myarc::internal::EncodeWorkspaceMetadata;
  constexpr uint64_t kHour = 60 * 60;
  constexpr uint64_t kWeek = 7 * 24 * kHour;
  auto model = new_workspace();
  const auto plain = EncodeWorkspaceMetadata(export_snapshot(*model));
  auto plain_root =
      plain ? base::JSONReader::ReadDict(*plain, base::JSON_PARSE_RFC)
            : std::nullopt;
  if (archive_interval_secs(*model) != 12 * kHour || !plain_root ||
      plain_root->contains("archive_interval_secs") ||
      set_archive_interval(*model, 6 * kHour).ok ||
      !set_archive_interval(*model, kWeek).ok ||
      archive_interval_secs(*model) != kWeek) {
    return false;
  }
  auto item = add_temporary_item(*model, 1);
  auto gone = add_temporary_item(*model, 1);
  archive_closed_tab(*model, gone.id, "https://example.test/", "", 100);
  const uint64_t ids[] = {item.id};
  const rust::Slice<const uint64_t> closable(ids, 1);
  auto_archive(*model, {}, closable, {}, 0);
  const auto encoded = EncodeWorkspaceMetadata(export_snapshot(*model));
  auto decoded = encoded ? DecodeWorkspaceMetadata(*encoded)
                         : myarc::internal::MetadataResult{};
  auto restored = new_workspace();
  if (!decoded.snapshot || decoded.snapshot->archive_interval_secs != kWeek ||
      !restore_snapshot(*restored, std::move(*decoded.snapshot)).ok ||
      archive_interval_secs(*restored) != kWeek) {
    return false;
  }
  // A day of passes archives nothing on the 7-day timer.
  for (uint64_t open = 0; open < 24 * kHour; open += 5 * 60) {
    if (!auto_archive(*restored, {}, closable, {}, 5 * 60).due.empty())
      return false;
  }
  auto root = base::JSONReader::ReadDict(*encoded, base::JSON_PARSE_RFC);
  if (!root || !root->contains("archive_interval_secs"))
    return false;
  for (const char* bad_value : {"x", "21600"}) {
    root->Set("archive_interval_secs", bad_value);
    const auto bad = base::WriteJson(*root);
    auto lenient = bad ? DecodeWorkspaceMetadata(*bad)
                       : myarc::internal::MetadataResult{};
    auto fallback = new_workspace();
    if (!lenient.snapshot ||
        !restore_snapshot(*fallback, std::move(*lenient.snapshot)).ok ||
        archive_interval_secs(*fallback) != 12 * kHour) {
      return false;
    }
  }
  auto cleared = clear_archived_tabs(*restored);
  if (!cleared.ok || cleared.id != 1 || !archived_tabs(*restored, 100).empty())
    return false;
  const auto empty = EncodeWorkspaceMetadata(export_snapshot(*restored));
  auto again = empty ? DecodeWorkspaceMetadata(*empty)
                     : myarc::internal::MetadataResult{};
  return again.snapshot && again.snapshot->archived.empty() &&
         again.snapshot->items.size() == 1 &&
         clear_archived_tabs(*restored).id == 0;
}

bool CheckDownloadsStack() {
  using myarc::library::AgeLabel;
  const base::Time now = base::Time::UnixEpoch() + base::Days(400);
  for (const auto& [age, label] :
       {std::pair(base::Seconds(-5), u"Just now"),
        std::pair(base::Seconds(59), u"Just now"),
        std::pair(base::Minutes(1), u"1 minute ago"),
        std::pair(base::Minutes(59), u"59 minutes ago"),
        std::pair(base::Hours(1), u"1 hour ago"),
        std::pair(base::Hours(15), u"15 hours ago"),
        std::pair(base::Hours(24), u"1 day ago"),
        std::pair(base::Days(3), u"3 days ago")}) {
    if (AgeLabel(now - age, now) != label) {
      return false;
    }
  }
  struct Download {
    int id;
    bool complete;
    bool operator==(const Download&) const = default;
  };
  // Newest first; 2 is still downloading.
  const std::vector<Download> newest_first = {{1, true}, {2, false}, {3, true},
                                              {4, true}, {5, true},  {6, true}};
  const std::vector<Download> rows = {
      {5, true}, {4, true}, {3, true}, {1, true}};
  return myarc::library::StackRows(newest_first) == rows &&
         myarc::library::StackRows(std::vector<Download>{{1, false}}).empty() &&
         myarc::library::StackRows(std::vector<Download>{{7, true}}) ==
             std::vector<Download>{{7, true}};
}

bool CheckArchiveFilter() {
  using myarc::library::ArchiveTimeRange;
  using myarc::library::MatchesArchiveFilter;
  const base::Time now = base::Time::UnixEpoch() + base::Days(400) +
                         base::Hours(12);
  // Space match.
  if (!MatchesArchiveFilter(2, now, now, std::nullopt, ArchiveTimeRange::kAny) ||
      !MatchesArchiveFilter(2, now, now, 2u, ArchiveTimeRange::kAny) ||
      MatchesArchiveFilter(2, now, now, 3u, ArchiveTimeRange::kAny) ||
      !MatchesArchiveFilter(0, now, now, 0u, ArchiveTimeRange::kAny) ||
      MatchesArchiveFilter(2, now, now, 0u, ArchiveTimeRange::kAny)) {
    return false;
  }
  // Calendar-day time ranges.
  return MatchesArchiveFilter(1, now, now, std::nullopt,
                              ArchiveTimeRange::kToday) &&
         !MatchesArchiveFilter(1, now - base::Days(1), now, std::nullopt,
                               ArchiveTimeRange::kToday) &&
         MatchesArchiveFilter(1, now - base::Days(6), now, std::nullopt,
                              ArchiveTimeRange::kLast7Days) &&
         !MatchesArchiveFilter(1, now - base::Days(7), now, std::nullopt,
                               ArchiveTimeRange::kLast7Days) &&
         MatchesArchiveFilter(1, now - base::Days(29), now, std::nullopt,
                              ArchiveTimeRange::kLast30Days) &&
         !MatchesArchiveFilter(1, now - base::Days(30), now, std::nullopt,
                               ArchiveTimeRange::kLast30Days);
}

// The folder hover panel's search matching and last-visit text.
bool CheckFolderPopoverLogic() {
  using namespace myarc::folder_popover;
  // Search: name, title and host/path, any case, spaces around the query
  // ignored; no match and an empty query.
  const std::u16string host_path = HostAndPath("Docs.Example.test", "/Guide/Intro");
  if (host_path != u"Docs.Example.test/Guide/Intro" ||
      HostAndPath("example.test", "/") != u"example.test" ||
      HostAndPath("example.test", "") != u"example.test" ||
      !MatchesLink(u"Reading list", u"Page", host_path, u"READING") ||
      !MatchesLink(u"", u"Design Tokens", host_path, u"tokens") ||
      !MatchesLink(u"", u"", host_path, u"docs.example") ||
      !MatchesLink(u"", u"", host_path, u"/guide/") ||
      !MatchesLink(u"", u"Design", host_path, u"  design ") ||
      !MatchesLink(u"", u"", host_path, u"") ||
      !MatchesLink(u"", u"", host_path, u"   ") ||
      MatchesLink(u"Reading list", u"Design Tokens", host_path, u"zebra")) {
    return false;
  }
  // Last-visit text, with the unknown, live and clock-skew cases.
  const base::Time now = base::Time::UnixEpoch() + base::Days(1000);
  for (const auto& [age, text] :
       {std::pair(base::Seconds(-5), u"Just now"),
        std::pair(base::Seconds(59), u"Just now"),
        std::pair(base::Minutes(1), u"1 minute ago"),
        std::pair(base::Minutes(59), u"59 minutes ago"),
        std::pair(base::Hours(1), u"1 hour ago"),
        std::pair(base::Hours(23), u"23 hours ago"),
        std::pair(base::Days(1), u"1 day ago"),
        std::pair(base::Days(6), u"6 days ago"),
        std::pair(base::Days(7), u"1 week ago"),
        std::pair(base::Days(15), u"2 weeks ago"),
        std::pair(base::Days(29), u"4 weeks ago"),
        std::pair(base::Days(30), u"1 month ago"),
        std::pair(base::Days(75), u"2 months ago"),
        std::pair(base::Days(364), u"12 months ago"),
        std::pair(base::Days(365), u"1 year ago"),
        std::pair(base::Days(800), u"2 years ago")}) {
    if (LastVisitText(now - age, false, now, u"example.test") != text) {
      return false;
    }
  }
  return LastVisitText(std::nullopt, false, now, u"example.test") ==
             u"example.test" &&
         LastVisitText(base::Time(), false, now, u"example.test") ==
             u"example.test" &&
         LastVisitText(now - base::Days(40), true, now, u"example.test") ==
             u"Open now" &&
         LastVisitText(std::nullopt, true, now, u"example.test") ==
             u"Open now" &&
         LastVisitText(std::nullopt, false, now, u"") == u"" &&
         CountText(0) == u"No results" && CountText(1) == u"1 link" &&
         CountText(12) == u"12 links";
}

// The Spaces index round-trips each Profile's Spaces in order, rewrites only
// the named Profile, and reads a tampered Local State dictionary safely.
bool CheckSpacesIndex() {
  using myarc::IndexedSpace;
  using Kind = IndexedSpace::IconKind;
  base::DictValue index;
  const std::vector<IndexedSpace> personal = {
      {.space_id = 1, .name = "Everyday"},
      {.space_id = 3, .name = "Home", .icon_kind = Kind::kEmoji, .icon = "🏠"}};
  const std::vector<IndexedSpace> work = {{.space_id = 2,
                                           .name = "Client",
                                           .icon_kind = Kind::kNamed,
                                           .icon = "book-open"}};
  if (!myarc::MergeIndexedSpaces(index, "Default", personal) ||
      !myarc::MergeIndexedSpaces(index, "Profile 1", work) ||
      // Unchanged entries report no change, so Local State isn't rewritten.
      myarc::MergeIndexedSpaces(index, "Profile 1", work)) {
    return false;
  }
  // Round trip through JSON, as Local State stores it.
  auto json = base::WriteJson(index);
  auto parsed = json ? base::JSONReader::ReadDict(*json, base::JSON_PARSE_RFC)
                     : std::nullopt;
  if (!parsed) {
    return false;
  }
  const std::vector<IndexedSpace> expected = {
      {"Default", 1, "Everyday", Kind::kUnset, "", false, 0},
      {"Default", 3, "Home", Kind::kEmoji, "🏠", false, 1},
      {"Profile 1", 2, "Client", Kind::kNamed, "book-open", false, 0}};
  if (myarc::DecodeSpacesIndex(*parsed) != expected) {
    return false;
  }
  // Reordering one Profile leaves the other alone; emptying it drops it.
  const std::vector<IndexedSpace> reordered = {personal[1], personal[0]};
  if (!myarc::MergeIndexedSpaces(index, "Default", reordered) ||
      myarc::DecodeSpacesIndex(index)[0].space_id != 3 ||
      myarc::DecodeSpacesIndex(index)[2].profile_dir != "Profile 1" ||
      !myarc::MergeIndexedSpaces(index, "Default", {}) ||
      myarc::DecodeSpacesIndex(index).size() != 1) {
    return false;
  }
  // Writers refuse path-like keys and skip invalid Spaces.
  const std::vector<IndexedSpace> bad_spaces = {
      {.space_id = 0, .name = "Zero"},
      {.space_id = 4, .name = ""},
      {.space_id = 5, .name = std::string(129, 'x')},
      {.space_id = 6, .name = "Ok", .icon_kind = Kind::kEmoji, .icon = ""}};
  if (myarc::MergeIndexedSpaces(index, "../Default", personal) ||
      myarc::MergeIndexedSpaces(index, "a/b", personal) ||
      myarc::MergeIndexedSpaces(index, "", personal) ||
      !myarc::MergeIndexedSpaces(index, "Profile 2", bad_spaces)) {
    return false;
  }
  auto decoded = myarc::DecodeSpacesIndex(index);
  if (decoded.size() != 2 || decoded[1].space_id != 6 ||
      decoded[1].icon_kind != Kind::kUnset) {
    return false;
  }
  // A tampered file: wrong types, bad ids, oversized or invalid text, path
  // keys, unknown icon kinds and too many entries.
  auto tampered = base::JSONReader::ReadDict(
      R"({"..": [{"id": "1", "name": "Up"}],
          "x/y": [{"id": "1", "name": "Path"}],
          "Profile 3": "not a list",
          "Profile 4": [7, {"id": 1, "name": "Int id"},
                        {"id": "01", "name": "Padded"},
                        {"id": "-1", "name": "Negative"},
                        {"id": "99999999999999999999", "name": "Overflow"},
                        {"id": "0", "name": "Zero"},
                        {"id": "2"},
                        {"id": "3", "name": ""},
                        {"id": "4", "name": "Icon", "icon_kind": 9,
                         "icon": "x"},
                        {"id": "5", "name": "Good", "icon_kind": 1,
                         "icon": "🚀"}]})",
      base::JSON_PARSE_RFC);
  if (!tampered) {
    return false;
  }
  tampered->Set("Profile 5",
                base::ListValue().Append(base::DictValue().Set("id", "1").Set(
                    "name", std::string(129, 'n'))));
  base::ListValue many;
  for (int i = 1; i <= 70; ++i) {
    many.Append(base::DictValue()
                    .Set("id", base::NumberToString(i))
                    .Set("name", "Space"));
  }
  tampered->Set("Profile 6", std::move(many));
  decoded = myarc::DecodeSpacesIndex(*tampered);
  size_t profile6 = 0;
  for (const auto& space : decoded) {
    profile6 += space.profile_dir == "Profile 6";
  }
  if (decoded.size() != 2 + myarc::kMaxIndexedSpaces ||
      decoded[0].profile_dir != "Profile 4" || decoded[0].space_id != 4 ||
      decoded[0].icon_kind != Kind::kUnset || decoded[1].space_id != 5 ||
      decoded[1].icon != "🚀" || decoded[1].order != 1 ||
      profile6 != myarc::kMaxIndexedSpaces) {
    return false;
  }
  // The writer stops adding Profiles at the cap; readers read no more.
  base::DictValue full;
  for (size_t i = 0; i < myarc::kMaxIndexedProfiles; ++i) {
    if (!myarc::MergeIndexedSpaces(full, "P" + base::NumberToString(i), work)) {
      return false;
    }
  }
  if (myarc::MergeIndexedSpaces(full, "Extra", work) ||
      !myarc::MergeIndexedSpaces(full, "P0", personal)) {
    return false;
  }
  // Pruning a deleted Profile frees its slot for a new one.
  if (!myarc::PruneSpacesIndex(
          full, [](std::string_view dir) { return dir != "P3"; }) ||
      full.Find("P3") || full.size() != myarc::kMaxIndexedProfiles - 1 ||
      myarc::PruneSpacesIndex(full, [](std::string_view) { return true; }) ||
      !myarc::MergeIndexedSpaces(full, "Extra", work)) {
    return false;
  }
  full.Set("Q", base::ListValue().Append(
                    base::DictValue().Set("id", "1").Set("name", "Over")));
  return myarc::DecodeSpacesIndex(full).size() ==
         myarc::kMaxIndexedProfiles + 1;
}

// The welcome record round trip across the bridge: a fresh workspace starts
// at the welcome, an existing one gets a finished welcome, an event's record
// decodes to the same state, a relaunch mid-reveal or mid-tour ends it, and a
// damaged record reads as finished.
bool CheckOnboarding() {
  using namespace myarc::foundation;
  auto fresh = onboarding_on_load(false, "", true);
  if (std::string(fresh.tour.state) != "welcome" ||
      fresh.effect != OnboardingEffect::Show || !fresh.animate ||
      !fresh.tour.offers_import) {
    return false;
  }
  auto existing = onboarding_on_load(false, "", false);
  if (std::string(existing.tour.state) != "complete" ||
      existing.effect != OnboardingEffect::None) {
    return false;
  }
  OnboardingEvent event;
  event.kind = OnboardingEventKind::ImportStarted;
  auto importing = onboarding_event(std::string(fresh.record), event);
  if (importing.effect != OnboardingEffect::OpenImport) {
    return false;
  }
  event.kind = OnboardingEventKind::ImportCommitted;
  event.content_hash = "ab12";
  event.space_ids.push_back(5);
  auto revealed = onboarding_event(std::string(importing.record), event);
  if (std::string(revealed.tour.state) != "reveal" ||
      revealed.effect != OnboardingEffect::Imported ||
      revealed.tour.theme_space != 5 || revealed.tour.offers_import) {
    return false;
  }
  auto decoded = onboarding_decode(std::string(revealed.record));
  if (decoded.state != revealed.tour.state || decoded.theme_space != 5) {
    return false;
  }
  // A relaunch mid-reveal ends the welcome, without animation.
  auto resumed = onboarding_on_load(true, std::string(revealed.record), false);
  if (std::string(resumed.tour.state) != "complete" || resumed.animate) {
    return false;
  }
  // The coach-mark tour's record, caught mid-way, ends with no card.
  auto legacy = onboarding_on_load(
      true,
      "{\"v\":1,\"state\":\"practice\",\"step\":2,\"done\":[1],"
      "\"skipped\":[],\"import\":null}",
      false);
  if (std::string(legacy.tour.state) != "complete" ||
      legacy.effect != OnboardingEffect::None) {
    return false;
  }
  return std::string(onboarding_decode("{broken").state) == "complete" &&
         std::string(onboarding_on_load(true, "{broken", true).tour.state) ==
             "complete";
}

// Boosts CRUD, origin matching, CSS sanitizer rejection, revision undo/reset,
// global kill switch, JSON round-trip, and corrupt-file `.bak` fallback.
bool CheckBoosts() {
  using namespace myarc::foundation;
  using myarc::internal::ReadBoostsFile;

  auto store = new_boost_store();
  if (!boosts_global_enabled(*store) || !boosts_list(*store, "").empty()) {
    return false;
  }

  // Create and reject invalid/non-HTTP(S) origins.
  rust::Vec<rust::String> bad_origins;
  bad_origins.push_back("chrome://settings");
  if (boosts_create(*store, "Bad", std::move(bad_origins), 100).ok) {
    return false;
  }

  rust::Vec<rust::String> origins;
  origins.push_back("HTTPS://Example.COM:443");
  const auto created = boosts_create(*store, "My Boost", std::move(origins), 100);
  if (!created.ok || created.id != 1) {
    return false;
  }
  const auto fetched = boosts_get(*store, created.id);
  if (fetched.size() != 1 || std::string(fetched[0].name) != "My Boost" ||
      std::string(fetched[0].display_host) != "example.com" ||
      !fetched[0].enabled || fetched[0].origins.size() != 1 ||
      std::string(fetched[0].origins[0]) != "https://example.com") {
    return false;
  }

  // Rename and search.
  if (!boosts_rename(*store, created.id, "Reader Mode", 101).ok ||
      boosts_list(*store, "reader").size() != 1 ||
      boosts_list(*store, "example.com").size() != 1 ||
      !boosts_list(*store, "unrelated").empty()) {
    return false;
  }

  // Appearance, hidden selectors, and custom CSS.
  BoostAppearanceRecord appearance;
  appearance.color_mode = BoostColorMode::Palette;
  appearance.palette = {.set = true,
                        .background = 0x112233,
                        .text = 0xEEEEEE,
                        .accent = 0x4488FF,
                        .contrast = 60,
                        .brightness = 55,
                        .saturation = 45,
                        .tint_strength = 75};
  appearance.font = BoostFontPreset::SystemMono;
  appearance.text_scale_pct = 115;
  appearance.text_transform = BoostTextTransform::Uppercase;
  if (!boosts_set_appearance(*store, created.id, appearance, 102).ok ||
      !boosts_add_hidden_selector(*store, created.id, ".promo-banner", 103).ok ||
      !boosts_set_custom_css(*store, created.id,
                             "main { max-width: 720px; filter: url(#ok); }", 104)
           .ok) {
    return false;
  }

  // CSS sanitizer and selector breakout rejection.
  for (const char* bad_css : {
           "@import url(https://evil.test/a.css);",
           "body { background: url(https://evil.test/a.png); }",
           "body { background: \\75 rl(http://evil.test/b.png); }",
           "body { background: image-set('a.png' 1x); }",
           "body { background: src('https://evil.test/c.png'); }",
       }) {
    if (boosts_set_custom_css(*store, created.id, bad_css, 105).ok ||
        boosts_inspect_css(bad_css).empty()) {
      return false;
    }
  }
  if (boosts_add_hidden_selector(*store, created.id, "} body { color: red", 105)
          .ok) {
    return false;
  }

  // Origin matching (exact, port/scheme mismatch, subdomain, look-alike, subframe).
  const std::string exact_css =
      std::string(boosts_compile_for_origin(*store, "https://example.com", false));
  if (exact_css.find("#112233") == std::string::npos ||
      exact_css.find(".promo-banner { display: none !important; }") ==
          std::string::npos ||
      exact_css.find("url(#ok)") == std::string::npos) {
    return false;
  }
  if (!boosts_compile_for_origin(*store, "http://example.com", false).empty() ||
      !boosts_compile_for_origin(*store, "https://example.com:8443", false)
           .empty() ||
      !boosts_compile_for_origin(*store, "https://sub.example.com", false)
           .empty() ||
      !boosts_compile_for_origin(*store, "https://example.com", true).empty() ||
      !boosts_compile_for_origin(*store, "chrome://settings", false).empty()) {
    return false;
  }

  // Enable subdomains and subframes; verify look-alike rejection.
  rust::Vec<rust::String> scope_origins;
  scope_origins.push_back("https://example.com");
  if (!boosts_set_scope(*store, created.id, std::move(scope_origins), true, true,
                        106)
           .ok ||
      boosts_compile_for_origin(*store, "https://sub.example.com", false)
          .empty() ||
      boosts_compile_for_origin(*store, "https://example.com", true).empty() ||
      !boosts_compile_for_origin(*store, "https://notexample.com", false)
           .empty() ||
      !boosts_compile_for_origin(*store, "https://example.com.evil.test", false)
           .empty()) {
    return false;
  }

  // Global kill switch.
  if (!boosts_set_global_enabled(*store, false) ||
      boosts_global_enabled(*store) ||
      !boosts_compile_for_origin(*store, "https://example.com", false).empty() ||
      !boosts_set_global_enabled(*store, true) ||
      boosts_compile_for_origin(*store, "https://example.com", false).empty()) {
    return false;
  }

  // Revision undo & reset.
  if (!boosts_reset(*store, created.id, 107).ok ||
      !boosts_compile_for_origin(*store, "https://example.com", false).empty() ||
      !boosts_undo(*store, created.id, 108).ok ||
      boosts_compile_for_origin(*store, "https://example.com", false).empty()) {
    return false;
  }

  // JSON round-trip.
  const rust::String encoded = boosts_encode_json(*store);
  auto restored = new_boost_store();
  const auto load = boosts_restore_json(
      *restored, rust::Slice<const uint8_t>(
                     reinterpret_cast<const uint8_t*>(encoded.data()),
                     encoded.size()));
  if (!load.ok || load.damaged ||
      std::string(boosts_compile_for_origin(*restored, "https://example.com",
                                            false)) != exact_css) {
    return false;
  }

  // Preview compilation does not require mutating the store.
  rust::Vec<rust::String> preview_selectors;
  preview_selectors.push_back("#cookie");
  const std::string preview_css = std::string(boosts_compile_preview(
      appearance, std::move(preview_selectors), "body { line-height: 1.6; }"));
  if (preview_css.find("#cookie { display: none !important; }") ==
          std::string::npos ||
      preview_css.find("line-height: 1.6") == std::string::npos) {
    return false;
  }

  // Delete.
  if (!boosts_delete(*restored, created.id).ok ||
      !boosts_list(*restored, "").empty()) {
    return false;
  }

  // Corrupt-file `.bak` fallback, `.corrupt` set-aside, and newer-version
  // read-only preservation.
  base::ScopedTempDir dir;
  if (!dir.CreateUniqueTempDir()) {
    return false;
  }
  const auto path = dir.GetPath().AppendASCII("myarc-boosts-v1.json");
  const auto backup = path.AddExtensionASCII("bak");
  const auto aside = path.AddExtensionASCII("corrupt");
  const auto write_store = [&](const BoostStore& s) {
    const rust::String json = boosts_encode_json(s);
    const std::string p = path.AsUTF8Unsafe();
    return write_workspace_file(
               rust::Str(p.data(), p.size()),
               rust::Slice<const uint8_t>(
                   reinterpret_cast<const uint8_t*>(json.data()), json.size()))
        .empty();
  };

  // First run: missing file + missing backup returns empty with no error.
  const auto first_run = ReadBoostsFile(path);
  if (first_run.json || !first_run.error.empty()) {
    return false;
  }

  // Write generation 1 ("Good") and generation 2 ("Newer").
  if (!boosts_rename(*store, created.id, "Good", 110).ok ||
      !write_store(*store) ||
      !boosts_rename(*store, created.id, "Newer", 111).ok ||
      !write_store(*store)) {
    return false;
  }
  const auto good_newest = ReadBoostsFile(path);
  if (!good_newest.json || good_newest.from_backup ||
      good_newest.json->find("Newer") == std::string::npos) {
    return false;
  }

  // Torn/corrupt main file -> restores `.bak` ("Good") and moves torn file to `.corrupt`.
  if (!base::WriteFile(path, R"({"version":1,"boo)")) {
    return false;
  }
  const auto torn = ReadBoostsFile(path);
  std::string kept;
  if (!torn.json || !torn.from_backup ||
      torn.json->find("Good") == std::string::npos || base::PathExists(path) ||
      !base::ReadFileToString(aside, &kept) || kept != R"({"version":1,"boo)") {
    return false;
  }

  // Missing main file with good `.bak` -> restores `.bak`.
  const auto missing = ReadBoostsFile(path);
  if (!missing.json || !missing.from_backup ||
      missing.json->find("Good") == std::string::npos) {
    return false;
  }

  // Unsupported newer schema version -> read-only error, not damaged, file untouched.
  if (!base::WriteFile(
          path,
          R"({"version":99,"global_enabled":true,"next_boost_id":1,"boosts":[]})")) {
    return false;
  }
  const auto newer = ReadBoostsFile(path);
  if (newer.json || newer.damaged || newer.error.empty() ||
      !base::PathExists(path)) {
    return false;
  }

  // Both main and backup damaged -> error, both preserved.
  if (!base::WriteFile(path, "{broken") || !base::WriteFile(backup, "{")) {
    return false;
  }
  const auto both = ReadBoostsFile(path);
  return !both.json && both.damaged && !both.error.empty() &&
         base::PathExists(path) && base::PathExists(backup);
}

bool CheckMediaScan() {
  bool is_video = false;
  if (!myarc::IsAllowedMediaExtension(base::FilePath::FromASCII("a.png"),
                                      &is_video) ||
      is_video ||
      !myarc::IsAllowedMediaExtension(base::FilePath::FromASCII("A.PNG")) ||
      !myarc::IsAllowedMediaExtension(base::FilePath::FromASCII("b.heic")) ||
      !myarc::IsAllowedMediaExtension(base::FilePath::FromASCII("c.mp4"),
                                      &is_video) ||
      !is_video ||
      !myarc::IsAllowedMediaExtension(base::FilePath::FromASCII("d.mov"))) {
    return false;
  }
  if (myarc::IsAllowedMediaExtension(base::FilePath::FromASCII("x.svg")) ||
      myarc::IsAllowedMediaExtension(base::FilePath::FromASCII("x.html")) ||
      myarc::IsAllowedMediaExtension(base::FilePath::FromASCII("x.dmg")) ||
      myarc::IsAllowedMediaExtension(base::FilePath::FromASCII("x.pdf")) ||
      myarc::IsAllowedMediaExtension(base::FilePath::FromASCII("x.txt"))) {
    return false;
  }

  base::ScopedTempDir root;
  base::ScopedTempDir outside;
  if (!root.CreateUniqueTempDir() || !outside.CreateUniqueTempDir()) {
    return false;
  }
  const base::FilePath dir = root.GetPath();
  const base::FilePath img1 = dir.AppendASCII("a.png");
  const base::FilePath vid1 = dir.AppendASCII("b.mov");
  const base::FilePath dot = dir.AppendASCII(".hidden.png");
  const base::FilePath svg = dir.AppendASCII("unsafe.svg");
  const base::FilePath nested_dir = dir.AppendASCII("sub");
  const base::FilePath nested = nested_dir.AppendASCII("deep.png");
  const base::FilePath escaped_target =
      outside.GetPath().AppendASCII("secret.png");
  const base::FilePath escaped_link = dir.AppendASCII("escape.png");
  if (!base::WriteFile(img1, "png") || !base::WriteFile(vid1, "mov") ||
      !base::WriteFile(dot, "dot") || !base::WriteFile(svg, "<svg/>") ||
      !base::CreateDirectory(nested_dir) || !base::WriteFile(nested, "deep") ||
      !base::WriteFile(escaped_target, "secret")) {
    return false;
  }
  base::CreateSymbolicLink(escaped_target, escaped_link);
  const base::Time t1 = base::Time::Now() - base::Hours(2);
  const base::Time t2 = base::Time::Now() - base::Minutes(5);
  base::TouchFile(img1, t1, t1);
  base::TouchFile(vid1, t2, t2);

  bool permission_denied = true;
  const std::vector<myarc::MediaRecord> items =
      myarc::ScanMediaDirectories({dir}, &permission_denied);
  if (permission_denied || items.size() != 2) {
    return false;
  }
  // Sorted newest-first: b.mov then a.png; dotfiles, svg, nested, and
  // symlink escapes are excluded.
  if (items[0].filename != u"b.mov" || !items[0].is_video) {
    return false;
  }
  if (items[1].filename != u"a.png" || items[1].is_video) {
    return false;
  }
  return true;
}

bool CheckScreenshotHelpers() {
  // Scaling preserves small sizes, caps the long side at 1280, never collapses
  // the minor axis to 0, and rejects empty/non-positive inputs.
  if (!myarc::ScaleScreenshotSize(gfx::Size(0, 500)).IsEmpty() ||
      !myarc::ScaleScreenshotSize(gfx::Size(500, 0)).IsEmpty() ||
      !myarc::ScaleScreenshotSize(gfx::Size(500, 500), 0).IsEmpty() ||
      myarc::ScaleScreenshotSize(gfx::Size(800, 600)) != gfx::Size(800, 600) ||
      myarc::ScaleScreenshotSize(gfx::Size(1280, 1280)) !=
          gfx::Size(1280, 1280) ||
      myarc::ScaleScreenshotSize(gfx::Size(2560, 1600)) !=
          gfx::Size(1280, 800) ||
      myarc::ScaleScreenshotSize(gfx::Size(1000, 2560)) !=
          gfx::Size(500, 1280) ||
      myarc::ScaleScreenshotSize(gfx::Size(10000, 2)) != gfx::Size(1280, 1)) {
    return false;
  }

  // URL eligibility accepts only valid http(s) URLs.
  if (!myarc::IsCapturableScreenshotUrl(GURL("https://example.com/")) ||
      !myarc::IsCapturableScreenshotUrl(GURL("http://127.0.0.1:8080/page")) ||
      myarc::IsCapturableScreenshotUrl(GURL()) ||
      myarc::IsCapturableScreenshotUrl(GURL("about:blank")) ||
      myarc::IsCapturableScreenshotUrl(GURL("chrome://settings")) ||
      myarc::IsCapturableScreenshotUrl(GURL("file:///tmp/page.html")) ||
      myarc::IsCapturableScreenshotUrl(GURL("view-source:https://example.com/")) ||
      myarc::IsCapturableScreenshotUrl(GURL("data:text/html,hi")) ||
      myarc::IsCapturableScreenshotUrl(GURL("javascript:alert(1)"))) {
    return false;
  }

  // Resize handles empty, within-limit, and oversized bitmaps.
  if (!myarc::ResizeScreenshotBitmap(SkBitmap()).drawsNothing()) {
    return false;
  }
  SkBitmap small;
  small.allocN32Pixels(64, 48);
  small.eraseColor(SkColorSetRGB(0x20, 0x40, 0x80));
  const SkBitmap kept = myarc::ResizeScreenshotBitmap(small);
  if (kept.drawsNothing() || kept.width() != 64 || kept.height() != 48) {
    return false;
  }
  SkBitmap large;
  large.allocN32Pixels(1600, 800);
  large.eraseColor(SkColorSetRGB(0x40, 0x80, 0xC0));
  const SkBitmap scaled = myarc::ResizeScreenshotBitmap(large);
  if (scaled.drawsNothing() || scaled.width() != 1280 ||
      scaled.height() != 640) {
    return false;
  }

  // Encoding returns empty for empty bitmaps, PNG for compact frames, and JPEG
  // fallback within the 600 KiB limit when PNG exceeds it.
  if (!myarc::EncodeScreenshotBitmap(SkBitmap()).data_base64.empty()) {
    return false;
  }
  const myarc::EncodedScreenshot png = myarc::EncodeScreenshotBitmap(small);
  std::string decoded_png;
  if (png.mime_type != "image/png" || png.width != 64 || png.height != 48 ||
      png.data_base64.empty() ||
      !base::Base64Decode(png.data_base64, &decoded_png) ||
      decoded_png.size() > myarc::kScreenshotMaxEncodedBytes) {
    return false;
  }
  SkBitmap noisy;
  noisy.allocN32Pixels(700, 500);
  uint32_t rng = 0x12345678u;
  for (int y = 0; y < noisy.height(); ++y) {
    for (int x = 0; x < noisy.width(); ++x) {
      rng ^= rng << 13;
      rng ^= rng >> 17;
      rng ^= rng << 5;
      *noisy.getAddr32(x, y) = SkColorSetARGB(0xFF, static_cast<uint8_t>(rng),
                              static_cast<uint8_t>(rng >> 8),
                              static_cast<uint8_t>(rng >> 16));
    }
  }
  const myarc::EncodedScreenshot jpg = myarc::EncodeScreenshotBitmap(noisy);
  std::string decoded_jpg;
  if (jpg.mime_type != "image/jpeg" || jpg.width != 700 || jpg.height != 500 ||
      jpg.data_base64.empty() ||
      !base::Base64Decode(jpg.data_base64, &decoded_jpg) ||
      decoded_jpg.size() > myarc::kScreenshotMaxEncodedBytes) {
    return false;
  }
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc == 2 && std::string(argv[1]) == "--dia") {
    if (!CheckDiaImport()) {
      std::cerr << "Dia bridge preview/apply checks failed\n";
      return 71;
    }
    std::cout << "Dia bridge preview/apply checks passed\n";
    return 0;
  }
  if (argc == 2 && std::string(argv[1]) == "--screenshot") {
    if (!CheckScreenshotHelpers()) {
      std::cerr << "Screenshot helper checks failed\n";
      return 1;
    }
    std::cout << "Screenshot helper checks passed\n";
    return 0;
  }
  if (!CheckDiaImport()) {
    std::cerr << "Dia bridge preview/apply checks failed\n";
    return 71;
  }
  if (!CheckFeedStoreLoadFailures() || !CheckFeedLiveEntries() ||
      !CheckFeedViewerPolicy()) {
    std::cerr << "Feed store preservation, Live Folder or viewer sandbox "
                 "checks failed\n";
    return 70;
  }
  auto workspace = myarc::foundation::new_workspace();
  auto second = myarc::foundation::new_workspace();
  if (std::string(myarc::foundation::current_name(*workspace)) != "Everyday") {
    return 1;
  }
  const auto renamed =
      myarc::foundation::rename_space(*workspace, 1, "Research");
  if (!renamed.ok || std::string(renamed.name) != "Research") {
    return 2;
  }
  const auto invalid = myarc::foundation::rename_space(*workspace, 1, "");
  if (invalid.ok || std::string(invalid.name) != "Research" ||
      invalid.error.empty()) {
    return 3;
  }
  const auto unknown = myarc::foundation::rename_space(*workspace, 2, "Other");
  if (unknown.ok || !unknown.name.empty()) {
    return 4;
  }
  const auto oversize =
      myarc::foundation::rename_space(*workspace, 1, std::string(129, 'x'));
  if (oversize.ok || std::string(oversize.name) != "Research") {
    return 5;
  }
  if (std::string(myarc::foundation::current_name(*second)) != "Everyday") {
    return 6;
  }
  for (int i = 0; i < 1000; ++i) {
    auto temporary = myarc::foundation::new_workspace();
    if (!myarc::foundation::rename_space(*temporary, 1, "Owned by Rust").ok) {
      return 7;
    }
  }
  if (!CheckWorkspaceFileFallback()) {
    std::cerr << "Workspace file fallback checks failed\n";
    return 40;
  }
  if (!MeasureWorkspaceSave()) {
    std::cerr << "Workspace save timing failed\n";
    return 41;
  }
  if (!CheckWorkspaceRecords()) {
    std::cerr << "Workspace record/transition checks failed\n";
    return 8;
  }
  if (!CheckR2Records()) {
    std::cerr << "R2 transition checks failed\n";
    return 10;
  }
  if (!CheckNativeSnapshotBounds()) {
    std::cerr << "Native snapshot count/URL-presence checks failed\n";
    return 11;
  }
  if (!CheckDeleteFirstSpace()) {
    std::cerr << "Delete-Space-1 checks failed\n";
    return 12;
  }
  if (!CheckMetadataRecords()) {
    std::cerr << "Metadata codec/bounds checks failed\n";
    return 9;
  }
  if (!CheckSavedTitles()) {
    std::cerr << "Saved title checks failed\n";
    return 13;
  }
  if (!CheckArchivedTabs()) {
    std::cerr << "Archived Tabs checks failed\n";
    return 14;
  }
  if (!CheckAutoArchive()) {
    std::cerr << "Auto Archive checks failed\n";
    return 15;
  }
  if (!CheckArchiveTimerAndClear()) {
    std::cerr << "Archive timer and Clear Archive checks failed\n";
    return 16;
  }
  if (!CheckMiniPlayer()) {
    std::cerr << "Mini player selection checks failed\n";
    return 17;
  }
  if (!CheckDownloadsStack()) {
    std::cerr << "Downloads stack checks failed\n";
    return 17;
  }
  if (!CheckArchiveFilter()) {
    std::cerr << "Archive filter checks failed\n";
    return 17;
  }
  if (!CheckFolderPopoverLogic()) {
    std::cerr << "Folder popover logic checks failed\n";
    return 42;
  }
  if (!CheckDormantTemporary()) {
    std::cerr << "Dormant temporary item checks failed\n";
    return 18;
  }
  if (!CheckMoveSpace()) {
    std::cerr << "Space reorder checks failed\n";
    return 19;
  }
  if (!CheckSpaceIcons()) {
    std::cerr << "Space icon checks failed\n";
    return 20;
  }
  if (!CheckSpaceThemes()) {
    std::cerr << "Space theme checks failed\n";
    return 22;
  }
  if (!CheckSpaceGradient()) {
    std::cerr << "Space gradient checks failed\n";
    return 44;
  }
  if (!CheckAgentSpaceTint()) {
    std::cerr << "Agent Space tint checks failed\n";
    return 43;
  }
  if (!CheckFirstSpace()) {
    std::cerr << "First Space checks failed\n";
    return 23;
  }
  if (!CheckSpacesIndex()) {
    std::cerr << "Spaces index checks failed\n";
    return 21;
  }
  if (!CheckAgentSpace()) {
    std::cerr << "Agent Space checks failed\n";
    return 24;
  }
  if (!CheckCollapsedPinnedSnapshot()) {
    std::cerr << "Collapsed pinned snapshot checks failed\n";
    return 40;
  }
  if (!CheckFolders()) {
    std::cerr << "Folder checks failed\n";
    return 25;
  }
  if (!CheckRenameAndDrop()) {
    std::cerr << "Rename and drop checks failed\n";
    return 26;
  }
  if (!CheckMainDevice()) {
    std::cerr << "Main device checks failed\n";
    return 45;
  }
  if (!CheckSplits()) {
    std::cerr << "Split checks failed\n";
    return 27;
  }
  if (!CheckOnboarding()) {
    std::cerr << "Onboarding checks failed\n";
    return 28;
  }
  if (!CheckBoosts()) {
    std::cerr << "Boosts checks failed\n";
    return 29;
  }
  if (!CheckMediaScan()) {
    std::cerr << "Media scan checks failed\n";
    return 30;
  }
  if (!CheckScreenshotHelpers()) {
    std::cerr << "Screenshot helper checks failed\n";
    return 31;
  }
  std::cout << "7 legacy C++/Rust checks passed, including 1000 ownership "
               "round trips; workspace transitions, Space 1 deletion and "
               "metadata codec, saved title, Archived Tabs, Auto Archive, "
               "archive timer, Clear Archive, downloads stack, dormant "
               "temporary item, Space reorder, Space icon, Space theme, Space "
               "gradient, first Space, Spaces index, agent Space, folder, "
               "rename and drop, main device, "
               "split, onboarding, and Boosts checks passed\n";
  return 0;
}
