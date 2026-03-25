#include <mbgl/storage/protocol_handler.hpp>

#include <map>
#include <mutex>
#include <shared_mutex>

namespace mbgl {

class ProtocolHandlerManager::Impl {
public:
    void addProtocol(const std::string& scheme, std::shared_ptr<ProtocolHandler> handler) {
        std::unique_lock lock(mutex_);
        handlers_[scheme] = std::move(handler);
    }

    void removeProtocol(const std::string& scheme) {
        std::unique_lock lock(mutex_);
        handlers_.erase(scheme);
    }

    std::shared_ptr<ProtocolHandler> handlerForURL(const std::string& url) const {
        // Extract scheme from URL: everything before "://"
        auto pos = url.find("://");
        if (pos == std::string::npos) {
            return nullptr;
        }
        std::string scheme = url.substr(0, pos);

        std::shared_lock lock(mutex_);
        auto it = handlers_.find(scheme);
        if (it != handlers_.end()) {
            return it->second;
        }
        return nullptr;
    }

private:
    mutable std::shared_mutex mutex_;
    std::map<std::string, std::shared_ptr<ProtocolHandler>> handlers_;
};

ProtocolHandlerManager::ProtocolHandlerManager()
    : impl(std::make_unique<Impl>()) {}

ProtocolHandlerManager* ProtocolHandlerManager::get() noexcept {
    static ProtocolHandlerManager instance;
    return &instance;
}

void ProtocolHandlerManager::addProtocol(const std::string& scheme, std::shared_ptr<ProtocolHandler> handler) {
    impl->addProtocol(scheme, std::move(handler));
}

void ProtocolHandlerManager::removeProtocol(const std::string& scheme) {
    impl->removeProtocol(scheme);
}

std::shared_ptr<ProtocolHandler> ProtocolHandlerManager::handlerForURL(const std::string& url) const {
    return impl->handlerForURL(url);
}

} // namespace mbgl
