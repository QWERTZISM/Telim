// Telim MTProto stage 2 (worker C) tests: access-hash cache +
// nested News builders. Offline only: no network, no credentials.
// Compile: g++ -std=c++17 -Wall -Wextra -I src
//   tests/test_mtproto2_c.cpp src/mtproto/news_tl.cpp
//   src/mtproto/access_hash.cpp src/mtproto/tl.cpp
//   src/mtproto/transport.cpp src/news/news_requests.cpp
//   -o /tmp/test_mt2c && /tmp/test_mt2c

#include <cstdio>
#include <string>
#include <vector>

#include "mtproto/access_hash.h"
#include "mtproto/news_tl.h"
#include "mtproto/tl.h"
#include "news/news_requests.h"

using namespace telim::mtproto;
using namespace telim::news;

static int failures = 0;
static int checks = 0;
#define CHECK(cond)                                                    \
    do {                                                               \
        checks++;                                                      \
        if (!(cond)) {                                                 \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                \
        }                                                              \
    } while (0)

static Bytes tlObject(uint32_t ctor, int64_t a) {
    TlWriter w;
    w.constructorId(ctor);
    w.i64(a);
    return w.take();
}
static Bytes tlObject(uint32_t ctor, int64_t a, int64_t b) {
    TlWriter w;
    w.constructorId(ctor);
    w.i64(a);
    w.i64(b);
    return w.take();
}

// Reads ctor + inputPeerChannel(id,hash); returns via refs.
static bool readInputPeerChannel(TlReader &r, int64_t &id, int64_t &hash) {
    if (r.constructorId() != kInputPeerChannelId) return false;
    id = r.i64();
    hash = r.i64();
    return r.ok();
}

static void testCacheBasics() {
    AccessHashCache c;
    CHECK(c.size() == 0 && c.hashCount() == 0);
    CHECK(!c.has(PeerKind::Channel, 100));
    CHECK(!c.get(PeerKind::Channel, 100).has_value());
    CHECK(!c.known(PeerKind::Channel, 100));
    CHECK(!c.hasAny(PeerKind::Channel));

    c.put(PeerKind::Channel, 100, 0x1122334455667788LL);
    c.put(PeerKind::User, 100, -42);  // same id, different kind
    c.put(PeerKind::Chat, 100, 7);
    CHECK(c.size() == 3 && c.hashCount() == 3);
    CHECK(c.get(PeerKind::Channel, 100).value() == 0x1122334455667788LL);
    CHECK(c.get(PeerKind::User, 100).value() == -42);
    CHECK(c.get(PeerKind::Chat, 100).value() == 7);
    CHECK(c.hasAny(PeerKind::User) && c.hasAny(PeerKind::Chat));

    // Replace, presence does not clobber, presence-only is not a hash.
    c.put(PeerKind::Channel, 100, 999);
    CHECK(c.get(PeerKind::Channel, 100).value() == 999);
    c.notePresent(PeerKind::Channel, 100);
    CHECK(c.get(PeerKind::Channel, 100).value() == 999);
    c.notePresent(PeerKind::Channel, 200);
    CHECK(c.known(PeerKind::Channel, 200));
    CHECK(!c.has(PeerKind::Channel, 200));
    CHECK(c.size() == 4 && c.hashCount() == 3);

    CHECK(c.erase(PeerKind::User, 100));
    CHECK(!c.erase(PeerKind::User, 100));
    CHECK(!c.known(PeerKind::User, 100));
    CHECK(c.get(PeerKind::Channel, 100).value() == 999);  // kind separation
    c.clear();
    CHECK(c.size() == 0 && !c.hasAny(PeerKind::Channel));
}

static void testIngest() {
    AccessHashCache c;
    CHECK(c.ingestFromTlObject(tlObject(kInputPeerUserId, 11, 111)));
    CHECK(c.get(PeerKind::User, 11).value() == 111);
    CHECK(c.ingestFromTlObject(tlObject(kInputPeerChatId, 22)));
    CHECK(c.known(PeerKind::Chat, 22) && !c.has(PeerKind::Chat, 22));
    CHECK(c.ingestFromTlObject(tlObject(kInputPeerChannelId, 33, 333)));
    CHECK(c.get(PeerKind::Channel, 33).value() == 333);
    CHECK(c.ingestFromTlObject(tlObject(kInputChannelId, 44, 444)));
    CHECK(c.get(PeerKind::Channel, 44).value() == 444);
    // Legacy inputChannel#afeb712e: channel_id:int + access_hash:long.
    {
        TlWriter w;
        w.constructorId(kInputChannelLegacyId);
        w.i32(55);
        w.i64(555);
        CHECK(c.ingestFromTlObject(w.take()));
        CHECK(c.get(PeerKind::Channel, 55).value() == 555);
    }
    // peer* forms: presence only, never clobber a known hash.
    CHECK(c.ingestFromTlObject(tlObject(kPeerUserId, 66)));
    CHECK(c.known(PeerKind::User, 66) && !c.has(PeerKind::User, 66));
    CHECK(c.ingestFromTlObject(tlObject(kPeerChatId, 77)));
    CHECK(c.known(PeerKind::Chat, 77));
    CHECK(c.ingestFromTlObject(tlObject(kPeerChannelId, 33)));
    CHECK(c.get(PeerKind::Channel, 33).value() == 333);
    CHECK(c.ingestFromTlObject(tlObject(kPeerChannelId, 88)));
    CHECK(c.known(PeerKind::Channel, 88) && !c.has(PeerKind::Channel, 88));

    // Unknown / truncated / trailing: false, cache untouched.
    const size_t before = c.size();
    CHECK(!c.ingestFromTlObject(tlObject(0xdeadbeefu, 1, 2)));
    CHECK(!c.ingestFromTlObject(Bytes{}));
    Bytes truncated = tlObject(kInputPeerChannelId, 99, 999);
    truncated.pop_back();
    CHECK(!c.ingestFromTlObject(truncated));
    CHECK(!c.known(PeerKind::Channel, 99));
    Bytes trailing = tlObject(kPeerChannelId, 1234);
    trailing.push_back(0);
    CHECK(!c.ingestFromTlObject(trailing));
    CHECK(!c.known(PeerKind::Channel, 1234));
    CHECK(c.size() == before);

    // Round-trip: appendInputPeer output ingests into a fresh cache.
    AccessHashCache src, dst;
    src.put(PeerKind::Channel, 4242, -987654321LL);
    TlWriter w;
    std::string err;
    CHECK(appendInputPeer(w, src, PeerKind::Channel, 4242, err));
    CHECK(dst.ingestFromTlObject(w.data()));
    CHECK(dst.get(PeerKind::Channel, 4242).value() == -987654321LL);
    // Chat append needs no hash; user/channel refuse by id.
    TlWriter w2;
    CHECK(appendInputPeer(w2, dst, PeerKind::Chat, 5, err));
    TlReader r(w2.data());
    CHECK(r.constructorId() == kInputPeerChatId && r.i64() == 5 && r.atEnd());
    TlWriter w3;
    CHECK(!appendInputPeer(w3, dst, PeerKind::User, 31337, err));
    CHECK(err.find("31337") != std::string::npos);
    CHECK(w3.size() == 0);
    CHECK(!appendInputChannel(w3, dst, 31338, err));
    CHECK(err.find("31338") != std::string::npos);
}

static void testScalarUnchanged() {
    Bytes out;
    std::string err;
    AccessHashCache empty;
    CHECK(newsRequestSerializable("feed.getSettings"));
    CHECK(!newsRequestSerializable("feed.getFeed"));
    CHECK(!newsRequestSerializable("feed.likePost"));
    CHECK(!newsRequestSerializable("feed.nope"));
    CHECK(!newsRequestSerializable("feed.nope", empty));

    CHECK(serializeNewsRequest(buildGetForYou(10, "hi", true), out, err));
    Bytes out2;
    CHECK(serializeNewsRequest(buildGetForYou(10, "hi", true), empty, out2,
                               err));
    CHECK(out == out2);  // scalar bytes identical via both overloads
    TlReader r(out);
    CHECK(r.constructorId() == 0x33b8e5ebu && r.i32() == 3);
    CHECK(r.string() == "hi" && r.i32() == 10 && r.atEnd());

    // Old overload still refuses nested builders (foundation contract).
    CHECK(!serializeNewsRequest(buildLikePost(123, 456), out, err));
    CHECK(err.find("access-hash") != std::string::npos);
    NewsPosition pos{1700000000, 123, 45};
    CHECK(!serializeNewsRequest(buildReadFeed(0, pos), out, err));
}

static void testNestedRefusalAndSuccess() {
    Bytes out;
    std::string err;
    AccessHashCache cache;
    // Refusal without hash, naming the peer; presence-only also refuses.
    CHECK(!newsRequestSerializable("feed.likePost", cache));
    CHECK(!serializeNewsRequest(buildLikePost(777, 42), cache, out, err));
    CHECK(err.find("777") != std::string::npos);
    CHECK(err.find("access_hash") != std::string::npos);
    cache.notePresent(PeerKind::Channel, 777);
    CHECK(!serializeNewsRequest(buildLikePost(777, 42), cache, out, err));
    // A hash for a different channel: serializable() is method-level
    // (necessary, not sufficient); serialise still refuses by id.
    cache.put(PeerKind::Channel, 888, 12345);
    CHECK(newsRequestSerializable("feed.likePost", cache));
    CHECK(!serializeNewsRequest(buildLikePost(777, 42), cache, out, err));
    CHECK(err.find("777") != std::string::npos);

    cache.put(PeerKind::Channel, 777, 0x0badf00dLL);
    CHECK(serializeNewsRequest(buildLikePost(777, 42), cache, out, err));
    {
        TlReader r(out);
        int64_t id = 0, hash = 0;
        CHECK(r.constructorId() == 0x1b4b627eu);  // feed.likePost
        CHECK(readInputPeerChannel(r, id, hash));
        CHECK(id == 777 && hash == 0x0badf00dLL);  // real hash, not 0
        CHECK(r.i32() == 42 && r.atEnd());
    }
    CHECK(serializeNewsRequest(buildDislikePost(777, 43), cache, out, err));
    {
        TlReader r(out);
        int64_t id = 0, hash = 0;
        CHECK(r.constructorId() == 0x4d70175cu);
        CHECK(readInputPeerChannel(r, id, hash) && id == 777);
        CHECK(r.i32() == 43 && r.atEnd());
    }
    // InputChannel builders.
    CHECK(serializeNewsRequest(buildSetChannelHidden(777, true), cache, out,
                               err));
    {
        TlReader r(out);
        CHECK(r.constructorId() == 0x1e9646f1u);
        CHECK(r.constructorId() == kInputChannelId);
        CHECK(r.i64() == 777 && r.i64() == 0x0badf00dLL);
        CHECK(r.boolean() == true && r.atEnd());
    }
    CHECK(serializeNewsRequest(buildMoveChannelToNews(777), cache, out, err));
    {
        TlReader r(out);
        CHECK(r.constructorId() == 0xd704f985u);
        CHECK(r.constructorId() == kInputChannelId);
        CHECK(r.i64() == 777 && r.i64() == 0x0badf00dLL);
        CHECK(r.boolean() == true && r.atEnd());
    }
    CHECK(!serializeNewsRequest(buildMoveChannelToNews(999), cache, out, err));
    CHECK(err.find("999") != std::string::npos);
}

static void testFeedPositionBuilders() {
    Bytes out;
    std::string err;
    AccessHashCache empty;  // FeedPosition needs no hash
    NewsPosition pos{1700000000, 555, 45};
    CHECK(newsRequestSerializable("feed.readFeed", empty));
    CHECK(newsRequestSerializable("feed.getFeed", empty));
    CHECK(serializeNewsRequest(buildReadFeed(3, pos), empty, out, err));
    {
        TlReader r(out);
        CHECK(r.constructorId() == 0xb436c1ffu);  // feed.readFeed
        CHECK(r.i32() == 3);
        CHECK(r.constructorId() == 0x5059dc73u);  // feedPosition
        CHECK(r.i32() == 1700000000);
        CHECK(r.constructorId() == kPeerChannelId && r.i64() == 555);
        CHECK(r.i32() == 45 && r.atEnd());
    }
    // getFeed: no position/settings.
    CHECK(serializeNewsRequest(buildGetFeed(0, nullptr, 0, 20, -7), empty,
                               out, err));
    {
        TlReader r(out);
        CHECK(r.constructorId() == 0x9be28f71u);
        CHECK(r.i32() == 0);   // flags
        CHECK(r.i32() == 0);   // filter_id
        CHECK(r.i32() == 0);   // add_offset
        CHECK(r.i32() == 20);  // limit
        CHECK(r.i64() == -7 && r.atEnd());
    }
    // getFeed: offset position + sources settings + offset_to_max_read.
    NewsSettingsValues sources;
    sources.excludeArchive = true;
    sources.filterIds = {2, 5};
    CHECK(serializeNewsRequest(
        buildGetFeed(1, &pos, 10, 30, 99, true, &sources), empty, out, err));
    {
        TlReader r(out);
        CHECK(r.constructorId() == 0x9be28f71u);
        CHECK(r.i32() == ((1 << 0) | (1 << 3) | (1 << 4)));  // flags
        CHECK(r.i32() == 1);                                 // filter_id
        CHECK(r.constructorId() == 0x13e71cbcu);  // feedSourcesSettings
        CHECK(r.i32() == 3);  // exclude_archive + filter_ids present
        CHECK(r.vectorHeader() == 2 && r.i32() == 2 && r.i32() == 5);
        CHECK(r.constructorId() == 0x5059dc73u);  // offset_position
        CHECK(r.i32() == 1700000000);
        CHECK(r.constructorId() == kPeerChannelId && r.i64() == 555);
        CHECK(r.i32() == 45);
        CHECK(r.i32() == 10 && r.i32() == 30 && r.i64() == 99 && r.atEnd());
    }
    // Settings with exclude_archive=false and empty filter list:
    // flags bit1 only (array present), empty vector on the wire.
    NewsSettingsValues bare;
    CHECK(serializeNewsRequest(buildGetFeed(0, nullptr, 0, 1, 0, false, &bare),
                               empty, out, err));
    {
        TlReader r(out);
        CHECK(r.constructorId() == 0x9be28f71u);
        CHECK(r.i32() == (1 << 4));
        CHECK(r.i32() == 0);
        CHECK(r.constructorId() == 0x13e71cbcu && r.i32() == 2);
        CHECK(r.vectorHeader() == 0);
        CHECK(r.i32() == 0 && r.i32() == 1 && r.i64() == 0 && r.atEnd());
    }
}

static void testVectorBuilders() {
    Bytes out;
    std::string err;
    AccessHashCache cache;
    cache.put(PeerKind::Channel, 100, 1000);
    cache.put(PeerKind::Channel, 200, 2000);

    // translatePosts: Vector<InputFeedPost> + to_lang.
    CHECK(serializeNewsRequest(buildTranslatePosts({{100, 1}, {200, 2}}, "fa"),
                               cache, out, err));
    {
        TlReader r(out);
        int64_t id = 0, hash = 0;
        CHECK(r.constructorId() == 0xe6d7795eu);
        CHECK(r.vectorHeader() == 2);
        CHECK(r.constructorId() == 0x86083459u);  // inputFeedPost
        CHECK(readInputPeerChannel(r, id, hash) && id == 100 && hash == 1000);
        CHECK(r.i32() == 1);
        CHECK(r.constructorId() == 0x86083459u);
        CHECK(readInputPeerChannel(r, id, hash) && id == 200 && hash == 2000);
        CHECK(r.i32() == 2);
        CHECK(r.string() == "fa" && r.atEnd());
    }
    CHECK(!serializeNewsRequest(buildTranslatePosts({{300, 1}}, "fa"), cache,
                                out, err));
    CHECK(err.find("300") != std::string::npos);
    // Empty vector needs no hash at serialise time.
    AccessHashCache empty;
    CHECK(serializeNewsRequest(buildTranslatePosts({}, "en"), empty, out, err));

    // reportFeedEvents: peer/msg/action/surface/flags + optionals.
    FeedEvent e;
    e.kind = FeedEventKind::Like;
    e.channelId = 100;
    e.postId = 9;
    e.surface = "feed";
    e.eventTime = 1700000001;
    e.randomId = 1234567890123LL;
    CHECK(serializeNewsRequest(buildReportFeedEvents({e}), cache, out, err));
    {
        TlReader r(out);
        int64_t id = 0, hash = 0;
        CHECK(r.constructorId() == 0xe4a2d5d0u);
        CHECK(r.vectorHeader() == 1);
        CHECK(r.constructorId() == 0x6f89170eu);  // inputFeedEvent
        CHECK(readInputPeerChannel(r, id, hash) && id == 100 && hash == 1000);
        CHECK(r.i32() == 9);
        CHECK(r.string() == "like_post");
        CHECK(r.string() == "feed");
        CHECK(r.i32() == ((1 << 5) | (1 << 6)));  // flags
        CHECK(r.i32() == 1700000001);             // event_time
        CHECK(r.i64() == 1234567890123LL && r.atEnd());  // random_id
    }

    // reportReadMetrics: peer + Vector<InputMessageReadMetric>.
    ReadMetricInput m;
    m.msgId = 7;
    m.viewId = 9876543210LL;
    m.timeInViewMs = 1500;
    m.activeTimeInViewMs = 1200;
    CHECK(serializeNewsRequest(buildReportReadMetrics(200, {m}), cache, out,
                               err));
    {
        TlReader r(out);
        int64_t id = 0, hash = 0;
        CHECK(r.constructorId() == 0x4067c5e6u);
        CHECK(readInputPeerChannel(r, id, hash) && id == 200 && hash == 2000);
        CHECK(r.vectorHeader() == 1);
        CHECK(r.constructorId() == 0xea8fc40du);  // inputMessageReadMetric
        CHECK(r.i32() == 7 && r.i64() == 9876543210LL);
        CHECK(r.i32() == 1500 && r.i32() == 1200);
        CHECK(r.i32() == 0 && r.i32() == 0);  // ratio permilles
        CHECK(r.i32() == 0 && r.atEnd());     // flags
    }

    // getPeerDialogs: Vector<InputDialogPeer>.
    CHECK(serializeNewsRequest(buildGetPeerDialogs({100, 200}), cache, out,
                               err));
    {
        TlReader r(out);
        int64_t id = 0, hash = 0;
        CHECK(r.constructorId() == 0xe470bcfdu);
        CHECK(r.vectorHeader() == 2);
        CHECK(r.constructorId() == 0xfcaafeb7u);  // inputDialogPeer
        CHECK(readInputPeerChannel(r, id, hash) && id == 100 && hash == 1000);
        CHECK(r.constructorId() == 0xfcaafeb7u);
        CHECK(readInputPeerChannel(r, id, hash) && id == 200 && hash == 2000);
        CHECK(r.atEnd());
    }
    CHECK(!serializeNewsRequest(buildGetPeerDialogs({100, 300}), cache, out,
                                err));
    CHECK(err.find("300") != std::string::npos);

    // Unknown method refused by both overloads.
    MtProtoRequest bogus;
    bogus.method = "feed.nope";
    bogus.tlConstructor = "feed.nope#12345678";
    bogus.params = telim::Json::makeObj();
    CHECK(!serializeNewsRequest(bogus, cache, out, err));
    CHECK(!serializeNewsRequest(bogus, out, err));
}

int main() {
    testCacheBasics();
    testIngest();
    testScalarUnchanged();
    testNestedRefusalAndSuccess();
    testFeedPositionBuilders();
    testVectorBuilders();
    std::printf("%s: %d checks, %d failures\n",
                failures ? "FAIL" : "PASS", checks, failures);
    return failures ? 1 : 0;
}
