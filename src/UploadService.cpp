#include "UploadService.h"
#include <sstream>
#include <iomanip>
#include <algorithm>

#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#pragma comment(lib, "winhttp.lib")
#endif

std::string DiffUploader::urlEncode(const std::string& value) {
    std::ostringstream escaped;
    escaped.fill('0');
    escaped << std::hex;

    for (char c : value) {
        if (isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || c == '.' || c == '~') {
            escaped << c;
        } else {
            escaped << std::uppercase;
            escaped << '%' << std::setw(2) << int(static_cast<unsigned char>(c));
            escaped << std::nouppercase;
        }
    }

    return escaped.str();
}

#ifdef _WIN32
UploadResult DiffUploader::httpPost(const std::string& host, const std::string& path,
                                     const std::string& postData, const std::string& contentType,
                                     const std::string& authHeader) {
    UploadResult result;
    result.success = false;

    HINTERNET hSession = NULL;
    HINTERNET hConnect = NULL;
    HINTERNET hRequest = NULL;

    try {
        // Initialize WinHTTP
        hSession = WinHttpOpen(L"ChangeLog Diff Uploader/1.0",
            WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
            WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS, 0);

        if (!hSession) {
            result.errorMessage = "Failed to initialize WinHTTP session";
            return result;
        }

        // Convert host to wide string
        int hostLen = MultiByteToWideChar(CP_UTF8, 0, host.c_str(), -1, NULL, 0);
        std::wstring wHost(hostLen, 0);
        MultiByteToWideChar(CP_UTF8, 0, host.c_str(), -1, &wHost[0], hostLen);

        // Connect (port 443 for HTTPS)
        hConnect = WinHttpConnect(hSession, wHost.c_str(), 443, 0);
        if (!hConnect) {
            result.errorMessage = "Failed to connect to host";
            WinHttpCloseHandle(hSession);
            return result;
        }

        // Convert path to wide string
        int pathLen = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, NULL, 0);
        std::wstring wPath(pathLen, 0);
        MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, &wPath[0], pathLen);

        // Open request
        hRequest = WinHttpOpenRequest(hConnect, L"POST", wPath.c_str(),
            NULL, WINHTTP_NO_REFERER,
            WINHTTP_DEFAULT_ACCEPT_TYPES,
            WINHTTP_FLAG_SECURE);

        if (!hRequest) {
            result.errorMessage = "Failed to open request";
            WinHttpCloseHandle(hConnect);
            WinHttpCloseHandle(hSession);
            return result;
        }

        // Build headers
        std::wstring headers = L"Content-Type: ";
        int ctLen = MultiByteToWideChar(CP_UTF8, 0, contentType.c_str(), -1, NULL, 0);
        std::wstring wContentType(ctLen, 0);
        MultiByteToWideChar(CP_UTF8, 0, contentType.c_str(), -1, &wContentType[0], ctLen);
        headers += wContentType;
        headers += L"\r\n";

        // Add authorization header if provided
        if (!authHeader.empty()) {
            int authLen = MultiByteToWideChar(CP_UTF8, 0, authHeader.c_str(), -1, NULL, 0);
            std::wstring wAuth(authLen, 0);
            MultiByteToWideChar(CP_UTF8, 0, authHeader.c_str(), -1, &wAuth[0], authLen);
            headers += wAuth;
            headers += L"\r\n";
        }

        // Send request
        DWORD dataLength = static_cast<DWORD>(postData.length());
        BOOL bResults = WinHttpSendRequest(hRequest,
            headers.c_str(), -1,
            (LPVOID)postData.c_str(), dataLength,
            dataLength, 0);

        if (!bResults) {
            result.errorMessage = "Failed to send request";
            WinHttpCloseHandle(hRequest);
            WinHttpCloseHandle(hConnect);
            WinHttpCloseHandle(hSession);
            return result;
        }

        // Receive response
        bResults = WinHttpReceiveResponse(hRequest, NULL);
        if (!bResults) {
            result.errorMessage = "Failed to receive response";
            WinHttpCloseHandle(hRequest);
            WinHttpCloseHandle(hConnect);
            WinHttpCloseHandle(hSession);
            return result;
        }

        // Read response
        DWORD dwSize = 0;
        DWORD dwDownloaded = 0;
        std::string responseData;

        do {
            dwSize = 0;
            if (!WinHttpQueryDataAvailable(hRequest, &dwSize)) {
                result.errorMessage = "Error in WinHttpQueryDataAvailable";
                break;
            }

            if (dwSize == 0)
                break;

            char* pszOutBuffer = new char[dwSize + 1];
            ZeroMemory(pszOutBuffer, dwSize + 1);

            if (!WinHttpReadData(hRequest, (LPVOID)pszOutBuffer, dwSize, &dwDownloaded)) {
                result.errorMessage = "Error in WinHttpReadData";
                delete[] pszOutBuffer;
                break;
            }

            responseData.append(pszOutBuffer, dwDownloaded);
            delete[] pszOutBuffer;

        } while (dwSize > 0);

        result.url = responseData;
        result.success = true;

    } catch (...) {
        result.errorMessage = "Unexpected error during HTTP request";
    }

    // Cleanup
    if (hRequest) WinHttpCloseHandle(hRequest);
    if (hConnect) WinHttpCloseHandle(hConnect);
    if (hSession) WinHttpCloseHandle(hSession);

    return result;
}
#else
UploadResult DiffUploader::httpPost(const std::string& host, const std::string& path,
                                     const std::string& postData, const std::string& contentType,
                                     const std::string& authHeader) {
    UploadResult result;
    result.success = false;
    result.errorMessage = "HTTP upload not implemented for this platform";
    return result;
}
#endif

UploadResult DiffUploader::uploadToPastebin(const std::string& content, const std::string& apiKey, const std::string& title) {
    UploadResult result;

    if (apiKey.empty()) {
        result.success = false;
        result.errorMessage = "Pastebin API key is required";
        return result;
    }

    std::string postData = "api_dev_key=" + urlEncode(apiKey) +
                          "&api_option=paste" +
                          "&api_paste_code=" + urlEncode(content);

    if (!title.empty()) {
        postData += "&api_paste_name=" + urlEncode(title);
    }

    // Set paste to expire in 1 month
    postData += "&api_paste_expire_date=1M";

    result = httpPost("pastebin.com", "/api/api_post.php", postData);

    if (result.success && result.url.find("http") == 0) {
        // URL is in the response body
        return result;
    } else if (result.success) {
        // Error message in response
        result.success = false;
        result.errorMessage = result.url;
        result.url.clear();
    }

    return result;
}

UploadResult DiffUploader::uploadToPaste2(const std::string& content, const std::string& title) {
    UploadResult result;

    std::string postData = "content=" + urlEncode(content) +
                          "&syntax=diff" +
                          "&expiry_days=7";

    if (!title.empty()) {
        postData += "&title=" + urlEncode(title);
    }

    result = httpPost("dpaste.com", "/api/v2/", postData);

    if (result.success) {
        // dpaste returns the URL directly in the response
        // Clean up the URL (remove whitespace/newlines)
        result.url.erase(std::remove_if(result.url.begin(), result.url.end(),
            [](char c) { return c == '\n' || c == '\r' || c == ' '; }), result.url.end());

        if (result.url.empty()) {
            result.success = false;
            result.errorMessage = "Empty response from dpaste";
        }
    }

    return result;
}

UploadResult DiffUploader::uploadToGist(const std::string& content, const std::string& token,
                                        const std::string& filename, const std::string& description,
                                        bool isPublic) {
    UploadResult result;

    if (token.empty()) {
        result.success = false;
        result.errorMessage = "GitHub personal access token is required";
        return result;
    }

    // Build JSON payload
    std::string escapedContent = content;
    // Simple JSON escaping
    size_t pos = 0;
    while ((pos = escapedContent.find("\\", pos)) != std::string::npos) {
        escapedContent.replace(pos, 1, "\\\\");
        pos += 2;
    }
    pos = 0;
    while ((pos = escapedContent.find("\"", pos)) != std::string::npos) {
        escapedContent.replace(pos, 1, "\\\"");
        pos += 2;
    }
    pos = 0;
    while ((pos = escapedContent.find("\n", pos)) != std::string::npos) {
        escapedContent.replace(pos, 1, "\\n");
        pos += 2;
    }
    pos = 0;
    while ((pos = escapedContent.find("\r", pos)) != std::string::npos) {
        escapedContent.replace(pos, 1, "\\r");
        pos += 2;
    }
    pos = 0;
    while ((pos = escapedContent.find("\t", pos)) != std::string::npos) {
        escapedContent.replace(pos, 1, "\\t");
        pos += 2;
    }

    std::string jsonPayload = "{";
    jsonPayload += "\"description\":\"" + description + "\",";
    jsonPayload += "\"public\":" + std::string(isPublic ? "true" : "false") + ",";
    jsonPayload += "\"files\":{";
    jsonPayload += "\"" + filename + "\":{";
    jsonPayload += "\"content\":\"" + escapedContent + "\"";
    jsonPayload += "}}}";

    std::string authHeader = "Authorization: token " + token;

    result = httpPost("api.github.com", "/gists", jsonPayload, "application/json", authHeader);

    if (result.success) {
        // Parse the JSON response to extract the URL
        // Look for "html_url":"https://gist.github.com/..."
        size_t urlPos = result.url.find("\"html_url\":\"");
        if (urlPos != std::string::npos) {
            urlPos += 12; // Skip past "html_url":"
            size_t endPos = result.url.find("\"", urlPos);
            if (endPos != std::string::npos) {
                result.url = result.url.substr(urlPos, endPos - urlPos);
            } else {
                result.success = false;
                result.errorMessage = "Failed to parse gist URL from response";
                result.url.clear();
            }
        } else {
            result.success = false;
            result.errorMessage = "Failed to find gist URL in response";
            result.url.clear();
        }
    }

    return result;
}
