#pragma once
#include <string>
#include <functional>

enum class UploadService {
    PASTEBIN,
    PASTE2,
    GITHUB_GIST
};

struct UploadResult {
    bool success;
    std::string url;
    std::string errorMessage;
};

class DiffUploader {
public:
    // Upload to Pastebin (requires API key)
    UploadResult uploadToPastebin(const std::string& content, const std::string& apiKey, const std::string& title = "");

    // Upload to Paste2/dpaste.com (no auth required)
    UploadResult uploadToPaste2(const std::string& content, const std::string& title = "");

    // Upload to GitHub Gist (requires personal access token)
    UploadResult uploadToGist(const std::string& content, const std::string& token, const std::string& filename = "diff.patch", const std::string& description = "", bool isPublic = true);

private:
    std::string urlEncode(const std::string& value);
    UploadResult httpPost(const std::string& host, const std::string& path, const std::string& postData, const std::string& contentType = "application/x-www-form-urlencoded", const std::string& authHeader = "");
};
