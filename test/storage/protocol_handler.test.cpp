#include <mbgl/storage/main_resource_loader.hpp>
#include <mbgl/storage/protocol_handler.hpp>
#include <mbgl/storage/resource.hpp>
#include <mbgl/storage/resource_options.hpp>
#include <mbgl/test/util.hpp>
#include <mbgl/util/client_options.hpp>
#include <mbgl/util/run_loop.hpp>

using namespace mbgl;

namespace {

/// Simple test handler that returns a fixed response for a given scheme.
class TestProtocolHandler : public ProtocolHandler {
public:
    explicit TestProtocolHandler(std::string scheme, std::string responseData)
        : scheme_(std::move(scheme)),
          responseData_(std::move(responseData)) {}

    bool canRequest(const std::string& url) const override {
        return url.rfind(scheme_ + "://", 0) == 0;
    }

    Response request(const Resource&) override {
        Response response;
        response.data = std::make_shared<const std::string>(responseData_);
        return response;
    }

private:
    std::string scheme_;
    std::string responseData_;
};

/// Handler that always returns an error.
class ErrorProtocolHandler : public ProtocolHandler {
public:
    explicit ErrorProtocolHandler(std::string scheme)
        : scheme_(std::move(scheme)) {}

    bool canRequest(const std::string& url) const override {
        return url.rfind(scheme_ + "://", 0) == 0;
    }

    Response request(const Resource&) override {
        Response response;
        response.error = std::make_unique<Response::Error>(
            Response::Error::Reason::Other, "Custom protocol error");
        return response;
    }

private:
    std::string scheme_;
};

} // anonymous namespace

// ---- ProtocolHandlerManager unit tests ----

TEST(ProtocolHandler, ManagerSingleton) {
    auto* mgr1 = ProtocolHandlerManager::get();
    auto* mgr2 = ProtocolHandlerManager::get();
    ASSERT_NE(nullptr, mgr1);
    EXPECT_EQ(mgr1, mgr2);
}

TEST(ProtocolHandler, HandlerForURLMatches) {
    auto handler = std::make_shared<TestProtocolHandler>("test-scheme", "hello");
    ProtocolHandlerManager::get()->addProtocol("test-scheme", handler);

    auto found = ProtocolHandlerManager::get()->handlerForURL("test-scheme://some/path");
    EXPECT_EQ(found.get(), handler.get());

    // Cleanup
    ProtocolHandlerManager::get()->removeProtocol("test-scheme");
}

TEST(ProtocolHandler, HandlerForURLNoMatch) {
    auto found = ProtocolHandlerManager::get()->handlerForURL("nonexistent://path");
    EXPECT_EQ(nullptr, found);
}

TEST(ProtocolHandler, HandlerForURLNoScheme) {
    auto found = ProtocolHandlerManager::get()->handlerForURL("/just/a/path");
    EXPECT_EQ(nullptr, found);
}

TEST(ProtocolHandler, RemoveProtocol) {
    auto handler = std::make_shared<TestProtocolHandler>("remove-me", "data");
    ProtocolHandlerManager::get()->addProtocol("remove-me", handler);
    EXPECT_NE(nullptr, ProtocolHandlerManager::get()->handlerForURL("remove-me://test"));

    ProtocolHandlerManager::get()->removeProtocol("remove-me");
    EXPECT_EQ(nullptr, ProtocolHandlerManager::get()->handlerForURL("remove-me://test"));
}

TEST(ProtocolHandler, ReplaceExistingHandler) {
    auto handler1 = std::make_shared<TestProtocolHandler>("replace-me", "first");
    auto handler2 = std::make_shared<TestProtocolHandler>("replace-me", "second");

    ProtocolHandlerManager::get()->addProtocol("replace-me", handler1);
    EXPECT_EQ(handler1.get(), ProtocolHandlerManager::get()->handlerForURL("replace-me://x").get());

    ProtocolHandlerManager::get()->addProtocol("replace-me", handler2);
    EXPECT_EQ(handler2.get(), ProtocolHandlerManager::get()->handlerForURL("replace-me://x").get());

    ProtocolHandlerManager::get()->removeProtocol("replace-me");
}

TEST(ProtocolHandler, MultipleProtocols) {
    auto handlerA = std::make_shared<TestProtocolHandler>("proto-a", "A");
    auto handlerB = std::make_shared<TestProtocolHandler>("proto-b", "B");

    ProtocolHandlerManager::get()->addProtocol("proto-a", handlerA);
    ProtocolHandlerManager::get()->addProtocol("proto-b", handlerB);

    EXPECT_EQ(handlerA.get(), ProtocolHandlerManager::get()->handlerForURL("proto-a://x").get());
    EXPECT_EQ(handlerB.get(), ProtocolHandlerManager::get()->handlerForURL("proto-b://x").get());

    ProtocolHandlerManager::get()->removeProtocol("proto-a");
    ProtocolHandlerManager::get()->removeProtocol("proto-b");
}

// ---- Integration tests with MainResourceLoader ----

TEST(ProtocolHandler, CustomProtocolRequestSucceeds) {
    util::RunLoop loop;
    MainResourceLoader fs(ResourceOptions{}, ClientOptions{});

    auto handler = std::make_shared<TestProtocolHandler>("custom-test", "Custom Response Data");
    ProtocolHandlerManager::get()->addProtocol("custom-test", handler);

    const Resource resource{Resource::Unknown, "custom-test://some/resource/path"};

    std::unique_ptr<AsyncRequest> req;
    req = fs.request(resource, [&](Response res) {
        req.reset();
        EXPECT_EQ(nullptr, res.error);
        ASSERT_TRUE(res.data.get());
        EXPECT_EQ("Custom Response Data", *res.data);
        loop.stop();
    });

    loop.run();

    ProtocolHandlerManager::get()->removeProtocol("custom-test");
}

TEST(ProtocolHandler, CustomProtocolReturnsError) {
    util::RunLoop loop;
    MainResourceLoader fs(ResourceOptions{}, ClientOptions{});

    auto handler = std::make_shared<ErrorProtocolHandler>("error-test");
    ProtocolHandlerManager::get()->addProtocol("error-test", handler);

    const Resource resource{Resource::Unknown, "error-test://some/path"};

    std::unique_ptr<AsyncRequest> req;
    req = fs.request(resource, [&](Response res) {
        req.reset();
        ASSERT_TRUE(res.error.get());
        EXPECT_EQ(Response::Error::Reason::Other, res.error->reason);
        EXPECT_EQ("Custom protocol error", res.error->message);
        loop.stop();
    });

    loop.run();

    ProtocolHandlerManager::get()->removeProtocol("error-test");
}

TEST(ProtocolHandler, CustomProtocolTakesPriority) {
    util::RunLoop loop;
    MainResourceLoader fs(ResourceOptions{}, ClientOptions{});

    // Register a custom handler that intercepts a URL that could otherwise
    // be handled by the asset file source.
    auto handler = std::make_shared<TestProtocolHandler>("asset", "Custom Asset Data");
    ProtocolHandlerManager::get()->addProtocol("asset", handler);

    const Resource resource{Resource::Unknown, "asset://test.json"};

    std::unique_ptr<AsyncRequest> req;
    req = fs.request(resource, [&](Response res) {
        req.reset();
        EXPECT_EQ(nullptr, res.error);
        ASSERT_TRUE(res.data.get());
        // Should get data from custom handler, not the built-in asset source
        EXPECT_EQ("Custom Asset Data", *res.data);
        loop.stop();
    });

    loop.run();

    ProtocolHandlerManager::get()->removeProtocol("asset");
}

TEST(ProtocolHandler, UnregisteredProtocolFallsThrough) {
    util::RunLoop loop;
    MainResourceLoader fs(ResourceOptions{}, ClientOptions{});

    // Request a URL with a scheme that has no handler and is not built-in.
    // Should get an "Unsupported resource request" error.
    const Resource resource{Resource::Unknown, "unregistered-proto://path"};

    std::unique_ptr<AsyncRequest> req;
    req = fs.request(resource, [&](Response res) {
        req.reset();
        ASSERT_TRUE(res.error.get());
        EXPECT_EQ(Response::Error::Reason::Other, res.error->reason);
        loop.stop();
    });

    loop.run();
}

TEST(ProtocolHandler, CanRequestReturnsTrueForCustomProtocol) {
    MainResourceLoader fs(ResourceOptions{}, ClientOptions{});

    // Before registering, the URL with a custom scheme may or may not be
    // requestable (the online file source may claim it can handle any URL).
    // Just verify that after registration, canRequest definitely returns true.

    auto handler = std::make_shared<TestProtocolHandler>("can-req", "data");
    ProtocolHandlerManager::get()->addProtocol("can-req", handler);

    const Resource resource{Resource::Unknown, "can-req://some/path"};
    EXPECT_TRUE(fs.canRequest(resource));

    ProtocolHandlerManager::get()->removeProtocol("can-req");
}
