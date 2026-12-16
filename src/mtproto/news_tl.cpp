// Telim — TL serialisation of News requests. See news_tl.h.

#include "mtproto/news_tl.h"

#include <cstdlib>

namespace telim::mtproto {

namespace {

enum class FieldType {
    Flags,
    Int,
    Long,
    Bool,
    Str,
    VecInt,
    VecStr,
    TrueFlag,
    InputPeer,
    InputChannel,
    FeedPosition,
    FeedSourcesSettings,
    VecFeedPost,
    VecFeedEvent,
    VecReadMetric,
    VecDialogPeer,
};

struct Field {
    const char *name;
    FieldType type;
    int flagBit;  // -1 = always present
};

struct MethodSpec {
    const char *method;
    std::vector<Field> fields;
    bool nested = false;            // carries nested TL objects
    bool needsChannelHash = false;  // nested InputPeer/InputChannel
};

// Nested-object constructor ids (api.tl, tdesktop scheme 0dd1acb).
constexpr uint32_t kFeedPositionId = 0x5059dc73u;        // date peer id
constexpr uint32_t kFeedSourcesSettingsId = 0x13e71cbcu; // flags ...
constexpr uint32_t kInputFeedPostId = 0x86083459u;       // peer msg_id
constexpr uint32_t kInputFeedEventId = 0x6f89170eu;      // peer msg_id ...
constexpr uint32_t kInputMessageReadMetricId = 0xea8fc40du;
constexpr uint32_t kInputDialogPeerId = 0xfcaafeb7u;       // peer
constexpr uint32_t kInputDialogPeerFolderId = 0x64600527u; // folder_id

// Field order/types from the api.tl lines cited in
// src/news/news_requests.h (tdesktop dev HEAD 0dd1acb scheme).
const std::vector<MethodSpec> &specs() {
    static const std::vector<MethodSpec> kSpecs = {
        // ---- scalar builders (foundation tranche, unchanged) ----
        // feed.getForYou#33b8e5eb flags:# refresh:flags.1?true
        //   query:flags.0?string limit:int
        {"feed.getForYou",
         {{"flags", FieldType::Flags, -1},
          {"refresh", FieldType::TrueFlag, 1},
          {"query", FieldType::Str, 0},
          {"limit", FieldType::Int, -1}}},
        // feed.getSponsoredMessages#87af16d4 flags:#
        //   for_you:flags.0?true
        {"feed.getSponsoredMessages",
         {{"flags", FieldType::Flags, -1},
          {"for_you", FieldType::TrueFlag, 0}}},
        // feed.getInterestCategories#ba7a1dba hash:long
        {"feed.getInterestCategories", {{"hash", FieldType::Long, -1}}},
        // feed.setInterestCategories#9f2958dc category_ids:Vector<int>
        {"feed.setInterestCategories",
         {{"category_ids", FieldType::VecInt, -1}}},
        // feed.getSettings#c840bdc7 (no params)
        {"feed.getSettings", {}},
        // feed.setForYouSettings#de270467 flags:#
        //   translate_to_lang:flags.0?string
        //   do_not_translate_langs:flags.1?Vector<string>
        {"feed.setForYouSettings",
         {{"flags", FieldType::Flags, -1},
          {"translate_to_lang", FieldType::Str, 0},
          {"do_not_translate_langs", FieldType::VecStr, 1}}},
        // feed.setSelectedTab#fc22dbd8 open_added:Bool
        {"feed.setSelectedTab", {{"open_added", FieldType::Bool, -1}}},
        // feed.setExpandedView#d09bf9b7 expanded_view:Bool
        {"feed.setExpandedView", {{"expanded_view", FieldType::Bool, -1}}},
        // feed.getHiddenChannels#ed7bf82b flags:#
        //   query:flags.0?string offset:string limit:int
        {"feed.getHiddenChannels",
         {{"flags", FieldType::Flags, -1},
          {"query", FieldType::Str, 0},
          {"offset", FieldType::Str, -1},
          {"limit", FieldType::Int, -1}}},
        // messages.getDialogFilters#efd48c89 (no params)
        {"messages.getDialogFilters", {}},
        // ---- nested builders (cache-aware overload only) ----
        // feed.getFeed#9be28f71 flags:# offset_to_max_read:flags.3?true
        //   filter_id:int settings:flags.4?FeedSourcesSettings
        //   offset_position:flags.0?FeedPosition add_offset:int
        //   limit:int max_position:flags.1?FeedPosition
        //   min_position:flags.2?FeedPosition hash:long
        // FeedPosition holds a plain Peer: no access hash needed.
        {"feed.getFeed",
         {{"flags", FieldType::Flags, -1},
          {"offset_to_max_read", FieldType::TrueFlag, 3},
          {"filter_id", FieldType::Int, -1},
          {"settings", FieldType::FeedSourcesSettings, 4},
          {"offset_position", FieldType::FeedPosition, 0},
          {"add_offset", FieldType::Int, -1},
          {"limit", FieldType::Int, -1},
          {"max_position", FieldType::FeedPosition, 1},
          {"min_position", FieldType::FeedPosition, 2},
          {"hash", FieldType::Long, -1}},
         true, false},
        // feed.readFeed#b436c1ff filter_id:int max_position:FeedPosition
        {"feed.readFeed",
         {{"filter_id", FieldType::Int, -1},
          {"max_position", FieldType::FeedPosition, -1}},
         true, false},
        // feed.setChannelHidden#1e9646f1 channel:InputChannel hidden:Bool
        {"feed.setChannelHidden",
         {{"channel", FieldType::InputChannel, -1},
          {"hidden", FieldType::Bool, -1}},
         true, true},
        // feed.likePost#1b4b627e peer:InputPeer msg_id:int
        {"feed.likePost",
         {{"peer", FieldType::InputPeer, -1},
          {"msg_id", FieldType::Int, -1}},
         true, true},
        // feed.dislikePost#4d70175c peer:InputPeer msg_id:int
        {"feed.dislikePost",
         {{"peer", FieldType::InputPeer, -1},
          {"msg_id", FieldType::Int, -1}},
         true, true},
        // feed.translatePosts#e6d7795e posts:Vector<InputFeedPost>
        //   to_lang:string
        {"feed.translatePosts",
         {{"posts", FieldType::VecFeedPost, -1},
          {"to_lang", FieldType::Str, -1}},
         true, true},
        // messages.reportFeedEvents#e4a2d5d0
        //   events:Vector<InputFeedEvent>
        {"messages.reportFeedEvents",
         {{"events", FieldType::VecFeedEvent, -1}}, true, true},
        // messages.reportReadMetrics#4067c5e6 peer:InputPeer
        //   metrics:Vector<InputMessageReadMetric>
        {"messages.reportReadMetrics",
         {{"peer", FieldType::InputPeer, -1},
          {"metrics", FieldType::VecReadMetric, -1}},
         true, true},
        // messages.getPeerDialogs#e470bcfd peers:Vector<InputDialogPeer>
        {"messages.getPeerDialogs",
         {{"peers", FieldType::VecDialogPeer, -1}}, true, true},
        // channels.editChannelNews#d704f985 channel:InputChannel
        //   news:Bool
        {"channels.editChannelNews",
         {{"channel", FieldType::InputChannel, -1},
          {"news", FieldType::Bool, -1}},
         true, true},
    };
    return kSpecs;
}

const MethodSpec *findSpec(const std::string &method) {
    for (const auto &spec : specs())
        if (method == spec.method) return &spec;
    return nullptr;
}

bool parseConstructorId(const std::string &tlConstructor, uint32_t &out) {
    const size_t hashPos = tlConstructor.rfind('#');
    if (hashPos == std::string::npos) return false;
    const std::string hex = tlConstructor.substr(hashPos + 1);
    if (hex.empty() || hex.size() > 8) return false;
    char *end = nullptr;
    const unsigned long v = std::strtoul(hex.c_str(), &end, 16);
    if (end == hex.c_str() || *end != '\0') return false;
    out = static_cast<uint32_t>(v);
    return true;
}

// ------------------------------------------------------ nested JSON -> TL
// Builder JSON shapes (src/news/news_requests.cpp): nested objects
// carry "_" plus TL field names; InputPeer/InputChannel access_hash
// is the placeholder 0 and is ignored here — the cache is the only
// source of real hashes.

bool fail(const std::string &method, const std::string &what,
          std::string &error) {
    error = method + ": " + what;
    return false;
}

const Json *requireField(const Json &obj, const char *name,
                         const std::string &method, std::string &error) {
    const Json *v = obj.find(name);
    if (!v) fail(method, std::string("missing param ") + name, error);
    return v;
}

// Resolves {"_":"inputPeerChannel","channel_id":N} / peer* / user /
// chat variants (or bare {"channel_id":N} etc.) to (kind, id).
bool peerRefOf(const Json &obj, PeerKind &kind, int64_t &id,
               const std::string &method, std::string &error) {
    if (!obj.isObject())
        return fail(method, "peer param is not an object", error);
    const Json *tag = obj.find("_");
    const std::string name = tag ? tag->asString("") : "";
    const char *idField = nullptr;
    if (name == "inputPeerUser" || name == "peerUser") {
        kind = PeerKind::User; idField = "user_id";
    } else if (name == "inputPeerChat" || name == "peerChat") {
        kind = PeerKind::Chat; idField = "chat_id";
    } else if (name == "inputPeerChannel" || name == "peerChannel" ||
               name.empty()) {
        kind = PeerKind::Channel; idField = "channel_id";
        if (name.empty() && !obj.find(idField)) {
            if (obj.find("user_id")) { kind = PeerKind::User; idField = "user_id"; }
            else if (obj.find("chat_id")) { kind = PeerKind::Chat; idField = "chat_id"; }
        }
    } else {
        return fail(method, "unsupported peer constructor " + name, error);
    }
    const Json *v = requireField(obj, idField, method, error);
    if (!v) return false;
    id = v->asInt(0);
    return true;
}

bool writeInputPeerJson(TlWriter &w, const AccessHashCache &cache,
                        const Json &obj, const std::string &method,
                        std::string &error) {
    PeerKind kind = PeerKind::Channel;
    int64_t id = 0;
    if (!peerRefOf(obj, kind, id, method, error)) return false;
    std::string sub;
    if (!appendInputPeer(w, cache, kind, id, sub))
        return fail(method, sub, error);
    return true;
}

bool writeInputChannelJson(TlWriter &w, const AccessHashCache &cache,
                           const Json &obj, const std::string &method,
                           std::string &error) {
    if (!obj.isObject())
        return fail(method, "channel param is not an object", error);
    const Json *tag = obj.find("_");
    if (tag && tag->asString("") != "inputChannel")
        return fail(method,
                    "unsupported channel constructor " + tag->asString(""),
                    error);
    const Json *v = requireField(obj, "channel_id", method, error);
    if (!v) return false;
    std::string sub;
    if (!appendInputChannel(w, cache, v->asInt(0), sub))
        return fail(method, sub, error);
    return true;
}

bool writePeerJson(TlWriter &w, const Json &obj,
                   const std::string &method, std::string &error) {
    PeerKind kind = PeerKind::Channel;
    int64_t id = 0;
    if (!peerRefOf(obj, kind, id, method, error)) return false;
    appendPeer(w, kind, id);
    return true;
}

// feedPosition#5059dc73 date:int peer:Peer id:int
bool writeFeedPositionJson(TlWriter &w, const Json &obj,
                           const std::string &method, std::string &error) {
    if (!obj.isObject())
        return fail(method, "FeedPosition param is not an object", error);
    const Json *date = requireField(obj, "date", method, error);
    const Json *peer = requireField(obj, "peer", method, error);
    const Json *id = requireField(obj, "id", method, error);
    if (!date || !peer || !id) return false;
    w.constructorId(kFeedPositionId);
    w.i32(static_cast<int32_t>(date->asInt(0)));
    if (!writePeerJson(w, *peer, method, error)) return false;
    w.i32(static_cast<int32_t>(id->asInt(0)));
    return true;
}

// feedSourcesSettings#13e71cbc flags:# exclude_archive:flags.0?true
//   filter_ids:flags.1?Vector<int>
// Builder JSON has no flags field: bit0 from exclude_archive, bit1
// from filter_ids presence (the builder always emits the array, so
// an explicitly empty list serialises as an empty vector).
bool writeFeedSourcesSettingsJson(TlWriter &w, const Json &obj,
                                  const std::string &method,
                                  std::string &error) {
    if (!obj.isObject())
        return fail(method, "FeedSourcesSettings param is not an object",
                    error);
    const Json *exclude = obj.find("exclude_archive");
    const Json *filterIds = obj.find("filter_ids");
    if (filterIds && !filterIds->isArray())
        return fail(method, "param filter_ids is not an array", error);
    int32_t flags = 0;
    if (exclude && exclude->asBool(false)) flags |= (1 << 0);
    if (filterIds) flags |= (1 << 1);
    w.constructorId(kFeedSourcesSettingsId);
    w.i32(flags);
    if (filterIds) {
        w.vectorHeader(static_cast<int32_t>(filterIds->arr.size()));
        for (const Json &item : filterIds->arr)
            w.i32(static_cast<int32_t>(item.asInt(0)));
    }
    return true;
}

struct OptionalField {
    const char *name;
    int flagBit;
    FieldType type;  // Int / Long / Str only
};

// Writes flags-gated scalar optionals in scheme order; a set bit
// with a missing param is a malformed builder, refused by name.
bool writeOptionals(TlWriter &w, const Json &obj, int64_t flags,
                    const std::vector<OptionalField> &fields,
                    const std::string &method, std::string &error) {
    for (const OptionalField &f : fields) {
        if (!(flags & (1LL << f.flagBit))) continue;
        const Json *v = requireField(obj, f.name, method, error);
        if (!v) return false;
        switch (f.type) {
            case FieldType::Int:
                w.i32(static_cast<int32_t>(v->asInt(0)));
                break;
            case FieldType::Long: w.i64(v->asInt(0)); break;
            case FieldType::Str: w.string(v->asString("")); break;
            default: break;
        }
    }
    return true;
}

// inputFeedPost#86083459 peer:InputPeer msg_id:int
bool writeFeedPostJson(TlWriter &w, const AccessHashCache &cache,
                       const Json &obj, const std::string &method,
                       std::string &error) {
    const Json *peer = requireField(obj, "peer", method, error);
    const Json *msgId = requireField(obj, "msg_id", method, error);
    if (!peer || !msgId) return false;
    w.constructorId(kInputFeedPostId);
    if (!writeInputPeerJson(w, cache, *peer, method, error)) return false;
    w.i32(static_cast<int32_t>(msgId->asInt(0)));
    return true;
}

// inputFeedEvent#6f89170e peer:InputPeer msg_id:int action:string
//   surface:string flags:# recommendation_id:flags.0?long
//   recommendation_rank:flags.1?int recommendation_role:flags.2?string
//   kind:flags.3?string duration_ms:flags.4?int event_time:flags.5?int
//   random_id:flags.6?long
bool writeFeedEventJson(TlWriter &w, const AccessHashCache &cache,
                        const Json &obj, const std::string &method,
                        std::string &error) {
    const Json *peer = requireField(obj, "peer", method, error);
    const Json *msgId = requireField(obj, "msg_id", method, error);
    const Json *action = requireField(obj, "action", method, error);
    const Json *surface = requireField(obj, "surface", method, error);
    if (!peer || !msgId || !action || !surface) return false;
    const Json *flagsJson = obj.find("flags");
    const int64_t flags = flagsJson ? flagsJson->asInt(0) : 0;
    w.constructorId(kInputFeedEventId);
    if (!writeInputPeerJson(w, cache, *peer, method, error)) return false;
    w.i32(static_cast<int32_t>(msgId->asInt(0)));
    w.string(action->asString(""));
    w.string(surface->asString(""));
    w.i32(static_cast<int32_t>(flags));
    static const std::vector<OptionalField> kOptionals = {
        {"recommendation_id", 0, FieldType::Long},
        {"recommendation_rank", 1, FieldType::Int},
        {"recommendation_role", 2, FieldType::Str},
        {"kind", 3, FieldType::Str},
        {"duration_ms", 4, FieldType::Int},
        {"event_time", 5, FieldType::Int},
        {"random_id", 6, FieldType::Long},
    };
    return writeOptionals(w, obj, flags, kOptionals, method, error);
}

// inputMessageReadMetric#ea8fc40d msg_id:int view_id:long
//   time_in_view_ms:int active_time_in_view_ms:int
//   height_to_viewport_ratio_permille:int
//   seen_range_ratio_permille:int flags:#
//   recommendation_id:flags.0?long recommendation_rank:flags.1?int
//   recommendation_role:flags.2?string surface:flags.3?string
//   event_time:flags.4?int
bool writeReadMetricJson(TlWriter &w, const Json &obj,
                         const std::string &method, std::string &error) {
    static const char *const kInts[] = {
        "msg_id", "time_in_view_ms", "active_time_in_view_ms",
        "height_to_viewport_ratio_permille",
        "seen_range_ratio_permille",
    };
    const Json *viewId = requireField(obj, "view_id", method, error);
    if (!viewId) return false;
    for (const char *name : kInts)
        if (!requireField(obj, name, method, error)) return false;
    const Json *flagsJson = obj.find("flags");
    const int64_t flags = flagsJson ? flagsJson->asInt(0) : 0;
    w.constructorId(kInputMessageReadMetricId);
    w.i32(static_cast<int32_t>(obj.find("msg_id")->asInt(0)));
    w.i64(viewId->asInt(0));
    for (size_t i = 1; i < sizeof(kInts) / sizeof(kInts[0]); ++i)
        w.i32(static_cast<int32_t>(obj.find(kInts[i])->asInt(0)));
    w.i32(static_cast<int32_t>(flags));
    static const std::vector<OptionalField> kOptionals = {
        {"recommendation_id", 0, FieldType::Long},
        {"recommendation_rank", 1, FieldType::Int},
        {"recommendation_role", 2, FieldType::Str},
        {"surface", 3, FieldType::Str},
        {"event_time", 4, FieldType::Int},
    };
    return writeOptionals(w, obj, flags, kOptionals, method, error);
}

// inputDialogPeer#fcaafeb7 peer:InputPeer
// inputDialogPeerFolder#64600527 folder_id:int
bool writeDialogPeerJson(TlWriter &w, const AccessHashCache &cache,
                         const Json &obj, const std::string &method,
                         std::string &error) {
    const Json *tag = obj.find("_");
    if (tag && tag->asString("") == "inputDialogPeerFolder") {
        const Json *folder = requireField(obj, "folder_id", method, error);
        if (!folder) return false;
        w.constructorId(kInputDialogPeerFolderId);
        w.i32(static_cast<int32_t>(folder->asInt(0)));
        return true;
    }
    const Json *peer = requireField(obj, "peer", method, error);
    if (!peer) return false;
    w.constructorId(kInputDialogPeerId);
    return writeInputPeerJson(w, cache, *peer, method, error);
}

bool writeNestedVector(TlWriter &w, const AccessHashCache &cache,
                       const Json &value, FieldType type,
                       const std::string &method, const char *fieldName,
                       std::string &error) {
    if (!value.isArray())
        return fail(method,
                    std::string("param ") + fieldName + " is not an array",
                    error);
    w.vectorHeader(static_cast<int32_t>(value.arr.size()));
    for (const Json &item : value.arr) {
        bool ok = false;
        switch (type) {
            case FieldType::VecFeedPost:
                ok = writeFeedPostJson(w, cache, item, method, error);
                break;
            case FieldType::VecFeedEvent:
                ok = writeFeedEventJson(w, cache, item, method, error);
                break;
            case FieldType::VecReadMetric:
                ok = writeReadMetricJson(w, item, method, error);
                break;
            case FieldType::VecDialogPeer:
                ok = writeDialogPeerJson(w, cache, item, method, error);
                break;
            default:
                ok = fail(method, "internal: bad nested vector type", error);
                break;
        }
        if (!ok) return false;
    }
    return true;
}

bool serializeImpl(const news::MtProtoRequest &request,
                   const AccessHashCache &cache, bool allowNested,
                   Bytes &out, std::string &error) {
    const MethodSpec *spec = findSpec(request.method);
    if (!spec) {
        error = request.method +
                " is not TL-serialised yet: unknown News method";
        return false;
    }
    if (spec->nested && !allowNested) {
        error = request.method +
                " is not TL-serialised yet: it carries nested objects "
                "(InputPeer/InputChannel/FeedPosition/...) that need "
                "access-hash resolution from a live MTProto session";
        return false;
    }
    uint32_t ctorId = 0;
    if (!parseConstructorId(request.tlConstructor, ctorId)) {
        error = request.method + ": bad constructor id in builder";
        return false;
    }
    const Json *flagsJson = request.params.find("flags");
    const int64_t flags = flagsJson ? flagsJson->asInt(0) : 0;
    TlWriter w;
    w.constructorId(ctorId);
    for (const Field &field : spec->fields) {
        if (field.flagBit >= 0 && !(flags & (1LL << field.flagBit)))
            continue;
        if (field.type == FieldType::TrueFlag) continue;  // zero bytes
        const Json *value = request.params.find(field.name);
        if (!value) {
            error = request.method + ": missing param " + field.name;
            return false;
        }
        bool ok = true;
        switch (field.type) {
            case FieldType::Flags:
            case FieldType::Int:
                w.i32(static_cast<int32_t>(value->asInt(0)));
                break;
            case FieldType::Long:
                w.i64(value->asInt(0));
                break;
            case FieldType::Bool:
                w.boolean(value->asBool(false));
                break;
            case FieldType::Str:
                w.string(value->asString(""));
                break;
            case FieldType::VecInt: {
                if (!value->isArray()) {
                    error = request.method + ": param " + field.name +
                            " is not an array";
                    return false;
                }
                w.vectorHeader(static_cast<int32_t>(value->arr.size()));
                for (const Json &item : value->arr)
                    w.i32(static_cast<int32_t>(item.asInt(0)));
                break;
            }
            case FieldType::VecStr: {
                if (!value->isArray()) {
                    error = request.method + ": param " + field.name +
                            " is not an array";
                    return false;
                }
                w.vectorHeader(static_cast<int32_t>(value->arr.size()));
                for (const Json &item : value->arr)
                    w.string(item.asString(""));
                break;
            }
            case FieldType::InputPeer:
                ok = writeInputPeerJson(w, cache, *value, request.method,
                                        error);
                break;
            case FieldType::InputChannel:
                ok = writeInputChannelJson(w, cache, *value, request.method,
                                           error);
                break;
            case FieldType::FeedPosition:
                ok = writeFeedPositionJson(w, *value, request.method, error);
                break;
            case FieldType::FeedSourcesSettings:
                ok = writeFeedSourcesSettingsJson(w, *value, request.method,
                                                  error);
                break;
            case FieldType::VecFeedPost:
            case FieldType::VecFeedEvent:
            case FieldType::VecReadMetric:
            case FieldType::VecDialogPeer:
                ok = writeNestedVector(w, cache, *value, field.type,
                                       request.method, field.name, error);
                break;
            case FieldType::TrueFlag:
                break;  // handled above
        }
        if (!ok) return false;
    }
    out = w.take();
    return true;
}

}  // namespace

bool newsRequestSerializable(const std::string &method) {
    const MethodSpec *spec = findSpec(method);
    return spec != nullptr && !spec->nested;
}

bool newsRequestSerializable(const std::string &method,
                             const AccessHashCache &cache) {
    const MethodSpec *spec = findSpec(method);
    if (!spec) return false;
    if (!spec->nested || !spec->needsChannelHash) return true;
    return cache.hasAny(PeerKind::Channel);
}

bool serializeNewsRequest(const news::MtProtoRequest &request, Bytes &out,
                          std::string &error) {
    // Scalar-only contract preserved from the foundation tranche:
    // nested builders refuse here even when hash-free (FeedPosition),
    // so existing callers do not silently gain new behaviour. Use
    // the cache overload for nested builders.
    static const AccessHashCache kEmpty;
    return serializeImpl(request, kEmpty, /*allowNested=*/false, out, error);
}

bool serializeNewsRequest(const news::MtProtoRequest &request,
                          const AccessHashCache &cache, Bytes &out,
                          std::string &error) {
    return serializeImpl(request, cache, /*allowNested=*/true, out, error);
}

}  // namespace telim::mtproto
