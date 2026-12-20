#pragma once
#include <string_view>

namespace m28 {
enum class Status {
    MediaVerified, SignatureUnchecked, CikUnavailable, CikUnwrapped,
    DataDecrypted, FsMounted, PeFound, EntryTaken
};
enum class Reason {
    None, NoOdk, BadWrap, EmptyCik, MissingFile, InvalidLength, ProviderUnavailable
};

constexpr std::string_view reason(Reason value) {
    switch (value) {
    case Reason::None: return "";
    case Reason::NoOdk: return "no_odk";
    case Reason::BadWrap: return "bad_wrap";
    case Reason::EmptyCik: return "empty_cik";
    case Reason::MissingFile: return "missing_file";
    case Reason::InvalidLength: return "invalid_length";
    case Reason::ProviderUnavailable: return "provider_unavailable";
    }
    return "unknown";
}
}
