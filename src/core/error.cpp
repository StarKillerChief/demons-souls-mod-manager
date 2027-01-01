// SPDX-License-Identifier: MIT
#include "desmm/error.hpp"

namespace desmm {

const char* code_name(ErrorCode c) {
    switch (c) {
        case ErrorCode::Ok: return "ok";
        case ErrorCode::ModIncompatible: return "mod.incompatible";
        case ErrorCode::ModUnsafe: return "mod.unsafe";
        case ErrorCode::NotApproved: return "mod.not_approved";
        case ErrorCode::ConvertMismatch: return "convert.mismatch";
        case ErrorCode::ConvertDamaged: return "convert.damaged";
        case ErrorCode::InvalidArgument: return "invalid_argument";
        case ErrorCode::IoError: return "io_error";
        case ErrorCode::NotFound: return "not_found";
        case ErrorCode::AlreadyExists: return "already_exists";
        case ErrorCode::GameRunning: return "game_running";
        case ErrorCode::Cancelled: return "cancelled";
        case ErrorCode::Unsupported: return "unsupported";
        case ErrorCode::InvalidModName: return "invalid_mod_name";
        case ErrorCode::VariantRequired: return "variant_required";
        case ErrorCode::VariantInvalid: return "variant_invalid";
        case ErrorCode::StateCorrupt: return "state_corrupt";
        case ErrorCode::SoulbrandtNotFound: return "soulbrandt_not_found";
        case ErrorCode::Internal: return "internal";
        case ErrorCode::ProfileActive: return "profile_active";
        case ErrorCode::NothingToInstall: return "nothing_to_install";
        case ErrorCode::NeedsNewerManager: return "needs_newer_manager";
        case ErrorCode::ArchiveUnreadable: return "archive.unreadable";
        case ErrorCode::ArchiveNotZip: return "archive.not_zip";
        case ErrorCode::ArchiveCorrupt: return "archive.corrupt";
        case ErrorCode::ArchiveTooManyEntries: return "archive.too_many_entries";
        case ErrorCode::ArchiveEntryTooLarge: return "archive.entry_too_large";
        case ErrorCode::ArchiveTooLarge: return "archive.too_large";
        case ErrorCode::ArchiveCompressionBomb: return "archive.compression_bomb";
        case ErrorCode::ArchiveUnsafePath: return "archive.unsafe_path";
        case ErrorCode::ArchiveSymlink: return "archive.symlink";
        case ErrorCode::ArchiveSpecialFile: return "archive.special_file";
        case ErrorCode::ArchiveEncrypted: return "archive.encrypted";
        case ErrorCode::ArchiveUnsupportedCompression: return "archive.unsupported_compression";
        case ErrorCode::ArchiveDuplicateEntry: return "archive.duplicate_entry";
        case ErrorCode::ArchiveNeedsMemory: return "archive.needs_memory";
        case ErrorCode::ArchiveMultiVolume: return "archive.multi_volume";
        case ErrorCode::InsecureUrl: return "net.insecure_url";
        case ErrorCode::NetworkError: return "net.error";
        case ErrorCode::HttpStatus: return "net.http_status";
        case ErrorCode::HashMismatch: return "net.hash_mismatch";
        case ErrorCode::HashRequired: return "net.hash_required";
        case ErrorCode::SizeMismatch: return "net.size_mismatch";
        case ErrorCode::ReleaseNotFound: return "github.release_not_found";
        case ErrorCode::AssetNotFound: return "github.asset_not_found";
        case ErrorCode::NexusNotAvailable: return "nexus.not_available";
        case ErrorCode::NexusSignInRequired: return "nexus.sign_in_required";
        case ErrorCode::NexusNeedsWebsite: return "nexus.needs_website";
        case ErrorCode::NexusRateLimited: return "nexus.rate_limited";
        case ErrorCode::NexusLinkExpired: return "nexus.link_expired";
        case ErrorCode::NexusBadAnswer: return "nexus.bad_answer";
        case ErrorCode::NexusPortBusy: return "nexus.port_busy";
        case ErrorCode::RestorePointNotFound: return "restore.not_found";
        case ErrorCode::RestoreSourceMissing: return "restore.source_missing";
        case ErrorCode::GeneratorFailed: return "generated.failed";
        case ErrorCode::GameFilesMissing: return "generated.game_files_missing";
    }
    return "unknown";
}

}  // namespace desmm
