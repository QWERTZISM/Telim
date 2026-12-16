// Telim — TL serialisation of News requests. See news_tl.h.

#include "mtproto/news_tl.h"

#include <cstdlib>

namespace telim::mtproto {

namespace {

enum class FieldType { Flags, Int, Long, Bool, Str, VecInt, VecStr, TrueFlag };

struct Field {
    const char *name;
    FieldType type;
    int flagBit;  // -1 = always present
};

struct MethodSpec {
    const char *method;
    std::vector<Field> fields;
};

// Field order/types from the api.tl lines cited in
// src/news/news_requests.h (tdesktop dev HEAD 0dd1acb scheme).
const std::vector<MethodSpec> &specs() {
    static const std::vector<MethodSpec> kSpecs = {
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

}  // namespace

bool newsRequestSerializable(const std::string &method) {
    return findSpec(method) != nullptr;
}

bool serializeNewsRequest(const news::MtProtoRequest &request, Bytes &out,
                          std::string &error) {
    const MethodSpec *spec = findSpec(request.method);
    if (!spec) {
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
            case FieldType::TrueFlag:
                break;  // handled above
        }
    }
    out = w.take();
    return true;
}

}  // namespace telim::mtproto
