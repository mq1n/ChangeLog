#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include <stdio.h>
#include <string>
#include <vector>
#include <iostream>
#include <filesystem>
#include <fstream>
#include <algorithm>
#include "GitDiffParser.h"
#include "FileTree.h"
#include "UploadService.h"

#define GL_SILENCE_DEPRECATION
#include <GLFW/glfw3.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef APIENTRY
#define APIENTRY
#endif
#include <windows.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <commdlg.h>
#endif

enum class ViewMode {
    UNIFIED,
    SIDE_BY_SIDE
};

enum class SidebarMode {
    FILES,
    COMMITS,
    DIFFS
};

enum class LineNumberMode {
    NONE,
    ABSOLUTE_NUMS,
    RELATIVE_NUMS
};

enum class AlignMode {
    LEFT,
    CENTER
};

enum class CompleteMode {
    COMPACT,    // Show only changes
    FULL        // Show full context
};

enum class HighlightMode {
    SYNTAX,     // Syntax-based highlighting
    DIFF_ONLY,  // Only diff colors (+-)
    NONE        // No highlighting
};

struct AppColors {
    ImVec4 addition = ImVec4(0.15f, 0.35f, 0.15f, 0.4f);
    ImVec4 deletion = ImVec4(0.35f, 0.15f, 0.15f, 0.4f);
    ImVec4 additionText = ImVec4(0.4f, 0.8f, 0.4f, 1.0f);
    ImVec4 deletionText = ImVec4(0.8f, 0.4f, 0.4f, 1.0f);
    ImVec4 headerBg = ImVec4(0.2f, 0.2f, 0.3f, 0.5f);
    ImVec4 lineNumText = ImVec4(0.5f, 0.5f, 0.5f, 1.0f);
};

struct SearchState {
    bool show = false;
    char buffer[128] = "";
    std::vector<int> matchLineIndices; 
    int currentMatchIndex = -1;
};

struct AppState {
    bool show_demo_window = false;
    std::vector<DiffFile> currentDiff;
    FileNode rootNode;
    GitDiffParser parser;
    std::string statusMessage = "Ready";
    char pathBuffer[256] = ".";
    char targetDirBuffer[256] = ".";
    const DiffFile* selectedFile = nullptr;
    float sidebarWidth = 350.0f;
    bool isDragging = false;

    ViewMode viewMode = ViewMode::UNIFIED;
    bool isDarkMode = true;
    std::vector<std::string> availablePatches;
    std::string loadedPatchPath;

    SidebarMode sidebarMode = SidebarMode::FILES;
    bool pendingSidebarSwitch = false;

    std::vector<GitCommit> commitList;
    std::vector<std::string> selectedCommitHashes;
    bool showUncommitted = false;

    std::string lastOutput;
    bool showOutputModal = false;

    AppColors colors;
    bool showColorSettings = false;
    SearchState search;
    bool showGoToLine = false;
    int goToLineTarget = 1;
    bool scrollToLine = false;
    int scrollToLineIndex = -1;
    GLFWwindow* window = nullptr;

    // Upload state
    bool showUploadDialog = false;
    int uploadServiceIndex = 0; // 0=Pastebin, 1=Paste2, 2=GitHub Gist
    char uploadApiKey[256] = "";
    char uploadTitle[256] = "";
    char uploadGistFilename[256] = "diff.patch";
    char uploadGistDescription[256] = "";
    bool uploadGistPublic = true;
    bool uploadInProgress = false;
    std::string uploadResultUrl = "";
    std::string uploadErrorMessage = "";
    DiffUploader uploader;

    // Customization settings
    bool showSettings = false;
    int contextLines = 3;
    float fontSize = 16.0f;
    LineNumberMode lineNumberMode = LineNumberMode::ABSOLUTE_NUMS;
    AlignMode alignMode = AlignMode::LEFT;
    CompleteMode completeMode = CompleteMode::FULL;
    HighlightMode highlightMode = HighlightMode::DIFF_ONLY;
};

static AppState* g_AppState = nullptr;

static void glfw_error_callback(int error, const char* description)
{
    fprintf(stderr, "GLFW Error %d: %s\n", error, description);
}

static void OpenFileInDefaultEditor(const std::string& path) {
#ifdef _WIN32
    std::filesystem::path absPath = std::filesystem::absolute(path);
    ShellExecuteA(nullptr, "open", absPath.string().c_str(), nullptr, nullptr, SW_SHOW);
#else
    std::string cmd = "xdg-open \"" + path + "\"";
    system(cmd.c_str());
#endif
}

static void OpenFileFolder(const std::string& filePath) {
#ifdef _WIN32
    std::filesystem::path absPath = std::filesystem::absolute(filePath);
    std::filesystem::path parentPath = absPath.parent_path();
    if (std::filesystem::exists(parentPath)) {
        ShellExecuteA(nullptr, "explore", parentPath.string().c_str(), nullptr, nullptr, SW_SHOW);
    }
#endif
}

static std::string ExecuteCommand(const std::string& cmd) {
    std::string result;
#ifdef _WIN32
    FILE* pipe = _popen(cmd.c_str(), "r");
    if (pipe) {
        char buffer[256];
        while (fgets(buffer, sizeof(buffer), pipe)) {
            result += buffer;
        }
        _pclose(pipe);
    }
#else
    FILE* pipe = popen(cmd.c_str(), "r");
    if (pipe) {
        char buffer[256];
        while (fgets(buffer, sizeof(buffer), pipe)) {
            result += buffer;
        }
        pclose(pipe);
    }
#endif
    return result;
}

static void StageFile(const std::string& repoPath, const std::string& filePath) {
    std::string cmd = "git -C \"" + repoPath + "\" add \"" + filePath + "\"";
    ExecuteCommand(cmd);
}

static void UnstageFile(const std::string& repoPath, const std::string& filePath) {
    std::string cmd = "git -C \"" + repoPath + "\" reset HEAD \"" + filePath + "\"";
    ExecuteCommand(cmd);
}

static std::string SelectFolderDialog() {
#ifdef _WIN32
    std::string result = "";
    IFileDialog* pfd = NULL;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pfd)))) {
        DWORD dwOptions;
        if (SUCCEEDED(pfd->GetOptions(&dwOptions))) {
            pfd->SetOptions(dwOptions | FOS_PICKFOLDERS);
        }
        if (SUCCEEDED(pfd->Show(NULL))) {
            IShellItem* psi;
            if (SUCCEEDED(pfd->GetResult(&psi))) {
                PWSTR pszFilePath = NULL;
                if (SUCCEEDED(psi->GetDisplayName(SIGDN_FILESYSPATH, &pszFilePath))) {
                    char buffer[MAX_PATH];
                    WideCharToMultiByte(CP_UTF8, 0, pszFilePath, -1, buffer, MAX_PATH, NULL, NULL);
                    result = buffer;
                    CoTaskMemFree(pszFilePath);
                }
                psi->Release();
            }
        }
        pfd->Release();
    }
    return result;
#else
    return "";
#endif
}

static std::string OpenFileDialog() {
#ifdef _WIN32
    char filename[MAX_PATH] = "";
    OPENFILENAMEA ofn;
    ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = NULL;
    ofn.lpstrFilter = "Diff/Patch Files\0*.diff;*.patch\0All Files\0*.*\0";
    ofn.lpstrFile = filename;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_HIDEREADONLY;
    ofn.lpstrDefExt = "diff";
    if (GetOpenFileNameA(&ofn)) return std::string(filename);
#endif
    return "";
}

static std::string SaveFileDialog() {
#ifdef _WIN32
    char filename[MAX_PATH] = "patch.diff";
    OPENFILENAMEA ofn;
    ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = NULL;
    ofn.lpstrFilter = "Diff Files\0*.diff\0Patch Files\0*.patch\0All Files\0*.*\0";
    ofn.lpstrFile = filename;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_EXPLORER | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_OVERWRITEPROMPT;
    ofn.lpstrDefExt = "diff";
    if (GetSaveFileNameA(&ofn)) return std::string(filename);
#endif
    return "";
}

static void RefreshPatchList(AppState& appState) {
    appState.availablePatches.clear();
    try {
        for (const auto& entry : std::filesystem::directory_iterator(appState.pathBuffer)) {
            if (entry.is_regular_file()) {
                std::string ext = entry.path().extension().string();
                if (ext == ".diff" || ext == ".patch") {
                    appState.availablePatches.push_back(entry.path().filename().string());
                }
            }
        }
    } catch (...) {}
}

static void UpdateDiffContent(AppState& appState, const std::string& content, const std::string& sourceName) {
    appState.currentDiff = appState.parser.parseDiff(content);
    FileTreeBuilder::cleanupTree(appState.rootNode);
    appState.rootNode = FileTreeBuilder::buildTree(appState.currentDiff);
    appState.selectedFile = nullptr;
    appState.statusMessage = "Loaded: " + sourceName;
    
    // Switch tab to Files
    appState.sidebarMode = SidebarMode::FILES;
    appState.pendingSidebarSwitch = true;
}

static void LoadDiff(AppState& appState, const std::string& path) {
    std::string absPath = path;
    if (path == ".") {
        absPath = std::filesystem::current_path().string();
    } else {
        try {
            absPath = std::filesystem::absolute(path).string();
        } catch (...) {}
    }

    std::string content;
    if (absPath.find(".diff") != std::string::npos || absPath.find(".patch") != std::string::npos) {
        // Loading a diff/patch file - don't change pathBuffer
        content = appState.parser.readDiffFile(absPath);
        appState.loadedPatchPath = absPath;
        UpdateDiffContent(appState, content, absPath);
    } else {
        // Loading a repository directory - update pathBuffer
        snprintf(appState.pathBuffer, sizeof(appState.pathBuffer), "%s", absPath.c_str());
        if (std::string(appState.targetDirBuffer) == "." || std::string(appState.targetDirBuffer).empty()) {
            snprintf(appState.targetDirBuffer, sizeof(appState.targetDirBuffer), "%s", absPath.c_str());
        }

        content = appState.parser.executeGitDiff(absPath);
        appState.loadedPatchPath.clear();
        RefreshPatchList(appState);
        appState.commitList = appState.parser.getCommits(absPath);
        UpdateDiffContent(appState, content, "Repo HEAD");
    }
}

static void glfw_drop_callback(GLFWwindow* window, int count, const char** paths) {
    if (count > 0 && g_AppState) LoadDiff(*g_AppState, paths[0]);
}

void SetupImGuiStyle(bool isDark) {
    ImGuiStyle& style = ImGui::GetStyle();
    if (isDark) {
        ImGui::StyleColorsDark();
        style.Colors[ImGuiCol_WindowBg] = ImVec4(0.13f, 0.14f, 0.15f, 1.00f);
        style.Colors[ImGuiCol_ChildBg] = ImVec4(0.13f, 0.14f, 0.15f, 1.00f);
    } else {
        ImGui::StyleColorsLight();
        style.Colors[ImGuiCol_WindowBg] = ImVec4(0.94f, 0.94f, 0.94f, 1.00f);
        style.Colors[ImGuiCol_ChildBg] = ImVec4(0.94f, 0.94f, 0.94f, 1.00f);
    }
    style.WindowPadding = ImVec2(8, 8);
    style.FramePadding = ImVec2(6, 4);
    style.ItemSpacing = ImVec2(8, 4);
    style.WindowRounding = 6;
    style.ChildRounding = 4;
    style.FrameRounding = 4;
    style.PopupRounding = 4;
}

bool RenderApplyButton(const char* label) {
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8, 2));
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.55f, 0.34f, 0.8f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.25f, 0.65f, 0.40f, 0.9f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.15f, 0.45f, 0.25f, 1.0f));
    bool pressed = ImGui::Button(label);
    ImGui::PopStyleColor(3);
    ImGui::PopStyleVar(2);
    return pressed;
}

void PerformSearch(AppState& appState, const DiffFile& file) {
    if (!appState.search.show || strlen(appState.search.buffer) == 0) {
        appState.search.matchLineIndices.clear();
        return;
    }
    
    appState.search.matchLineIndices.clear();
    std::string term = appState.search.buffer;
    auto toLower = [](std::string s) { 
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c){ return std::tolower(c); }); 
        return s; 
    };
    term = toLower(term);
    
    int lineIdx = 0;
    for (const auto& hunk : file.hunks) {
        lineIdx++; 
        for (const auto& line : hunk.lines) {
            std::string content = toLower(line.content);
            if (content.find(term) != std::string::npos) {
                appState.search.matchLineIndices.push_back(lineIdx);
            }
            lineIdx++;
        }
    }
}

void RenderFileTree(AppState& appState, FileNode* node) {
    if (!node) return;
    
    for (auto* child : node->sortedChildren) {
        ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_SpanAvailWidth;
        if (!child->isDirectory && appState.selectedFile == child->diffFile) {
            flags |= ImGuiTreeNodeFlags_Selected;
        }
        
        // Construct label
        std::string label = child->name;
        if (!child->isDirectory && (child->totalAdditions > 0 || child->totalDeletions > 0)) {
            char buf[32];
            snprintf(buf, 32, " (+%d/-%d)", child->totalAdditions, child->totalDeletions);
            label += buf;
        }

        if (child->isDirectory) {
            bool open = ImGui::TreeNodeEx(label.c_str(), flags);
            if (ImGui::BeginPopupContextItem()) {
                if (ImGui::MenuItem("Open Folder in Explorer")) {
                     std::string fullPath = std::string(appState.pathBuffer) + "/" + child->fullPath;
                     OpenFileFolder(fullPath);
                }
                ImGui::EndPopup();
            }
            if (open) {
                RenderFileTree(appState, child);
                ImGui::TreePop();
            }
        } else {
            flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
            ImGui::TreeNodeEx(label.c_str(), flags);
            
            if (ImGui::BeginPopupContextItem()) {
                if (ImGui::MenuItem("Open with Default Editor")) {
                     std::string path = child->diffFile->newName;
                     if (path == "/dev/null") path = child->diffFile->oldName;
                     std::filesystem::path fullPath = std::filesystem::path(appState.pathBuffer) / path;
                     OpenFileInDefaultEditor(fullPath.string());
                }
                if (ImGui::MenuItem("Open Containing Folder")) {
                     std::string path = child->diffFile->newName;
                     if (path == "/dev/null") path = child->diffFile->oldName;
                     std::filesystem::path fullPath = std::filesystem::path(appState.pathBuffer) / path;
                     OpenFileFolder(fullPath.string());
                }
                ImGui::Separator();
                if (ImGui::MenuItem("Stage File")) {
                     std::string path = child->diffFile->newName;
                     if (path == "/dev/null") path = child->diffFile->oldName;
                     StageFile(appState.pathBuffer, path);
                     appState.statusMessage = "Staged: " + path;
                }
                if (ImGui::MenuItem("Unstage File")) {
                     std::string path = child->diffFile->newName;
                     if (path == "/dev/null") path = child->diffFile->oldName;
                     UnstageFile(appState.pathBuffer, path);
                     appState.statusMessage = "Unstaged: " + path;
                }
                ImGui::EndPopup();
            }
            
            if (ImGui::IsItemClicked()) {
                appState.selectedFile = child->diffFile;
                appState.search.matchLineIndices.clear();
                appState.search.currentMatchIndex = -1;
            }
        }
    }
}

void RenderUnifiedView(AppState& appState, const DiffFile& file) {
    int numCols = appState.lineNumberMode == LineNumberMode::NONE ? 1 : 3;
    if (ImGui::BeginTable("UnifiedTable", numCols, ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY)) {
        if (appState.lineNumberMode != LineNumberMode::NONE) {
            ImGui::TableSetupColumn("Old", ImGuiTableColumnFlags_WidthFixed, 40.0f);
            ImGui::TableSetupColumn("New", ImGuiTableColumnFlags_WidthFixed, 40.0f);
        }
        ImGui::TableSetupColumn("Code", ImGuiTableColumnFlags_WidthStretch);

        ImGui::PushStyleColor(ImGuiCol_Text, appState.colors.lineNumText);
        
        int lineRowIndex = 0;
        
        for (const auto& hunk : file.hunks) {
            ImGui::TableNextRow();
            lineRowIndex++;
            
            ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, ImGui::GetColorU32(appState.colors.headerBg));
            ImGui::TableSetColumnIndex(2); 
            
            ImGui::PushID(&hunk);
            if (RenderApplyButton("Apply")) {
                ApplyResult result = appState.parser.applyPatchHunk(appState.targetDirBuffer, file, hunk);
                if (result.success) appState.statusMessage = "Applied hunk successfully.";
                else {
                    appState.statusMessage = "Failed to apply hunk.";
                    appState.lastOutput = result.message;
                    appState.showOutputModal = true;
                }
            }
            ImGui::PopID();
            ImGui::SameLine();
            ImGui::Text("  %s", hunk.header.c_str());
            
            for (const auto& line : hunk.lines) {
                ImGui::TableNextRow();
                
                // Scroll to Line Logic
                if (appState.scrollToLine && appState.scrollToLineIndex == lineRowIndex) {
                    ImGui::SetScrollHereY(0.5f);
                    appState.scrollToLine = false;
                }
                
                // Highlight Search Logic
                if (appState.search.show && !appState.search.matchLineIndices.empty()) {
                    for (int matchIdx : appState.search.matchLineIndices) {
                        if (matchIdx == lineRowIndex) {
                            ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, ImGui::GetColorU32(ImVec4(0.6f, 0.6f, 0.2f, 0.5f)));
                            if (appState.search.currentMatchIndex >= 0 && 
                                appState.search.currentMatchIndex < appState.search.matchLineIndices.size() &&
                                appState.search.matchLineIndices[appState.search.currentMatchIndex] == lineRowIndex) {
                                ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, ImGui::GetColorU32(ImVec4(0.8f, 0.8f, 0.2f, 0.8f)));
                            }
                        }
                    }
                }
                
                lineRowIndex++;
                
                ImVec4 bgCol = ImVec4(0,0,0,0);
                ImVec4 textCol = ImGui::GetStyle().Colors[ImGuiCol_Text];

                // Apply highlighting based on mode
                if (appState.highlightMode != HighlightMode::NONE) {
                    if (line.type == DiffLineType::ADDITION) {
                        if (appState.highlightMode == HighlightMode::DIFF_ONLY || appState.highlightMode == HighlightMode::SYNTAX) {
                            bgCol = appState.colors.addition;
                            textCol = appState.colors.additionText;
                        }
                    } else if (line.type == DiffLineType::DELETION) {
                        if (appState.highlightMode == HighlightMode::DIFF_ONLY || appState.highlightMode == HighlightMode::SYNTAX) {
                            bgCol = appState.colors.deletion;
                            textCol = appState.colors.deletionText;
                        }
                    }
                }
                
                if (bgCol.w != 0)
                    ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, ImGui::GetColorU32(bgCol));

                if (appState.lineNumberMode != LineNumberMode::NONE) {
                    ImGui::TableSetColumnIndex(0);
                    if (line.oldLineNum != -1) {
                        if (appState.lineNumberMode == LineNumberMode::ABSOLUTE_NUMS) {
                            ImGui::Text("%d", line.oldLineNum);
                        } else {  // RELATIVE_NUMS
                            ImGui::Text("%d", abs(line.oldLineNum - (hunk.lines.empty() ? 0 : hunk.lines[0].oldLineNum)));
                        }
                    }

                    ImGui::TableSetColumnIndex(1);
                    if (line.newLineNum != -1) {
                        if (appState.lineNumberMode == LineNumberMode::ABSOLUTE_NUMS) {
                            ImGui::Text("%d", line.newLineNum);
                        } else {  // RELATIVE_NUMS
                            ImGui::Text("%d", abs(line.newLineNum - (hunk.lines.empty() ? 0 : hunk.lines[0].newLineNum)));
                        }
                    }
                }

                ImGui::TableSetColumnIndex(appState.lineNumberMode == LineNumberMode::NONE ? 0 : 2);
                ImGui::PushStyleColor(ImGuiCol_Text, textCol);

                // Make line selectable and clickable
                ImGuiSelectableFlags flags = ImGuiSelectableFlags_AllowDoubleClick | ImGuiSelectableFlags_SpanAllColumns;
                if (ImGui::Selectable(line.content.c_str(), false, flags, ImVec2(0, 0))) {
                    // Double-click to copy
                    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                        glfwSetClipboardString(appState.window, line.content.c_str());
                        appState.statusMessage = "Copied line to clipboard";
                    }
                }

                // Right-click context menu
                ImGui::PushID(&line);
                if (ImGui::BeginPopupContextItem()) {
                    if (ImGui::MenuItem("Copy Line")) {
                        glfwSetClipboardString(appState.window, line.content.c_str());
                        appState.statusMessage = "Copied line to clipboard";
                    }
                    ImGui::EndPopup();
                }
                ImGui::PopID();

                ImGui::PopStyleColor();
            }
        }
        ImGui::PopStyleColor();
        ImGui::EndTable();
    }
}

void RenderSideBySideView(AppState& appState, const DiffFile& file) {
    if (ImGui::BeginTable("SideBySideTable", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY)) {
        ImGui::TableSetupColumn("L#", ImGuiTableColumnFlags_WidthFixed, 30.0f);
        ImGui::TableSetupColumn("Old Content", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("R#", ImGuiTableColumnFlags_WidthFixed, 30.0f);
        ImGui::TableSetupColumn("New Content", ImGuiTableColumnFlags_WidthStretch);

        ImGui::PushStyleColor(ImGuiCol_Text, appState.colors.lineNumText);

        for (const auto& hunk : file.hunks) {
            ImGui::TableNextRow();
            ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, ImGui::GetColorU32(appState.colors.headerBg));
            ImGui::TableSetColumnIndex(1); 
            
            ImGui::PushID(&hunk);
            if (RenderApplyButton("Apply")) {
                ApplyResult result = appState.parser.applyPatchHunk(appState.targetDirBuffer, file, hunk);
                if (result.success) appState.statusMessage = "Applied hunk successfully.";
                else {
                    appState.statusMessage = "Failed to apply hunk.";
                    appState.lastOutput = result.message;
                    appState.showOutputModal = true;
                }
            }
            ImGui::PopID();
            ImGui::SameLine();
            ImGui::Text("%s", hunk.header.c_str());
            ImGui::TableSetColumnIndex(3); ImGui::Text("%s", hunk.header.c_str());

            for (const auto& line : hunk.lines) {
                ImGui::TableNextRow();
                ImVec4 delBg = appState.colors.deletion;
                ImVec4 addBg = appState.colors.addition;
                
                if (line.type == DiffLineType::CONTEXT) {
                    ImGui::TableSetColumnIndex(0); ImGui::Text("%d", line.oldLineNum);
                    ImGui::TableSetColumnIndex(1);
                    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_Text]);

                    // Make line selectable and clickable
                    ImGuiSelectableFlags flags = ImGuiSelectableFlags_AllowDoubleClick;
                    ImGui::PushID(("left_" + std::to_string((size_t)&line)).c_str());
                    if (ImGui::Selectable(line.content.c_str(), false, flags, ImVec2(0, 0))) {
                        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                            glfwSetClipboardString(appState.window, line.content.c_str());
                            appState.statusMessage = "Copied line to clipboard";
                        }
                    }
                    if (ImGui::BeginPopupContextItem()) {
                        if (ImGui::MenuItem("Copy Line")) {
                            glfwSetClipboardString(appState.window, line.content.c_str());
                            appState.statusMessage = "Copied line to clipboard";
                        }
                        ImGui::EndPopup();
                    }
                    ImGui::PopID();

                    ImGui::PopStyleColor();

                    ImGui::TableSetColumnIndex(2); ImGui::Text("%d", line.newLineNum);
                    ImGui::TableSetColumnIndex(3);
                    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_Text]);

                    // Make line selectable and clickable (right side)
                    ImGui::PushID(("right_" + std::to_string((size_t)&line)).c_str());
                    if (ImGui::Selectable(line.content.c_str(), false, flags, ImVec2(0, 0))) {
                        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                            glfwSetClipboardString(appState.window, line.content.c_str());
                            appState.statusMessage = "Copied line to clipboard";
                        }
                    }
                    if (ImGui::BeginPopupContextItem()) {
                        if (ImGui::MenuItem("Copy Line")) {
                            glfwSetClipboardString(appState.window, line.content.c_str());
                            appState.statusMessage = "Copied line to clipboard";
                        }
                        ImGui::EndPopup();
                    }
                    ImGui::PopID();

                    ImGui::PopStyleColor();
                }
                else if (line.type == DiffLineType::DELETION) {
                    ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, ImGui::GetColorU32(delBg), 1);
                    ImGui::TableSetColumnIndex(0); ImGui::Text("%d", line.oldLineNum);
                    ImGui::TableSetColumnIndex(1);
                    ImGui::PushStyleColor(ImGuiCol_Text, appState.colors.deletionText);

                    // Make line selectable and clickable
                    ImGuiSelectableFlags flags = ImGuiSelectableFlags_AllowDoubleClick;
                    ImGui::PushID(("del_" + std::to_string((size_t)&line)).c_str());
                    if (ImGui::Selectable(line.content.c_str(), false, flags, ImVec2(0, 0))) {
                        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                            glfwSetClipboardString(appState.window, line.content.c_str());
                            appState.statusMessage = "Copied line to clipboard";
                        }
                    }
                    if (ImGui::BeginPopupContextItem()) {
                        if (ImGui::MenuItem("Copy Line")) {
                            glfwSetClipboardString(appState.window, line.content.c_str());
                            appState.statusMessage = "Copied line to clipboard";
                        }
                        ImGui::EndPopup();
                    }
                    ImGui::PopID();

                    ImGui::PopStyleColor();
                }
                else if (line.type == DiffLineType::ADDITION) {
                    ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, ImGui::GetColorU32(addBg), 3);
                    ImGui::TableSetColumnIndex(2); ImGui::Text("%d", line.newLineNum);
                    ImGui::TableSetColumnIndex(3);
                    ImGui::PushStyleColor(ImGuiCol_Text, appState.colors.additionText);

                    // Make line selectable and clickable
                    ImGuiSelectableFlags flags = ImGuiSelectableFlags_AllowDoubleClick;
                    ImGui::PushID(("add_" + std::to_string((size_t)&line)).c_str());
                    if (ImGui::Selectable(line.content.c_str(), false, flags, ImVec2(0, 0))) {
                        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                            glfwSetClipboardString(appState.window, line.content.c_str());
                            appState.statusMessage = "Copied line to clipboard";
                        }
                    }
                    if (ImGui::BeginPopupContextItem()) {
                        if (ImGui::MenuItem("Copy Line")) {
                            glfwSetClipboardString(appState.window, line.content.c_str());
                            appState.statusMessage = "Copied line to clipboard";
                        }
                        ImGui::EndPopup();
                    }
                    ImGui::PopID();

                    ImGui::PopStyleColor();
                }
            }
        }
        ImGui::PopStyleColor();
        ImGui::EndTable();
    }
}

int main(int, char**)
{
    glfwSetErrorCallback(glfw_error_callback);
    if (!glfwInit())
        return 1;

#ifdef _WIN32
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
#endif

    const char* glsl_version = "#version 130";
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
    
    GLFWwindow* window = glfwCreateWindow(1600, 900, "ChangeLog", nullptr, nullptr);
    if (window == nullptr)
        return 1;
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    glfwSetDropCallback(window, glfw_drop_callback);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO(); (void)io;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    SetupImGuiStyle(true);
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init(glsl_version);

    AppState appState;
    appState.window = window;
    g_AppState = &appState;

    std::string cwd = std::filesystem::current_path().string();
    LoadDiff(appState, cwd); 

    while (!glfwWindowShouldClose(window))
    {
        glfwPollEvents();

        if (ImGui::IsKeyDown(ImGuiKey_LeftCtrl) && ImGui::IsKeyPressed(ImGuiKey_F)) {
            appState.search.show = !appState.search.show;
            if (appState.search.show) ImGui::SetWindowFocus("SearchPopup");
        }
        if (ImGui::IsKeyDown(ImGuiKey_LeftCtrl) && ImGui::IsKeyPressed(ImGuiKey_G)) {
            appState.showGoToLine = !appState.showGoToLine;
        }

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(viewport->WorkPos);
        ImGui::SetNextWindowSize(viewport->WorkSize);
        
        ImGuiWindowFlags hostFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus | ImGuiWindowFlags_MenuBar;
        
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        
        ImGui::Begin("MainHost", nullptr, hostFlags);
        ImGui::PopStyleVar(3);
        
        // MENU BAR
        if (ImGui::BeginMenuBar()) {
             if (ImGui::BeginMenu("File")) {
                 if (ImGui::MenuItem("Open Repo...")) {
                      std::string path = SelectFolderDialog();
                      if(!path.empty()) LoadDiff(appState, path);
                 }
                 if (ImGui::MenuItem("Open Patch File...")) {
                      std::string path = OpenFileDialog();
                      if(!path.empty()) LoadDiff(appState, path);
                 }
                 if (ImGui::MenuItem("Paste Diff (Clipboard)")) {
                      const char* clipboard = glfwGetClipboardString(window);
                      if (clipboard) UpdateDiffContent(appState, clipboard, "Clipboard");
                 }
                 ImGui::Separator();
                 if (ImGui::MenuItem("Exit")) glfwSetWindowShouldClose(window, true);
                 ImGui::EndMenu();
             }
             if (ImGui::BeginMenu("Repository")) {
                 if (ImGui::MenuItem("Refresh")) LoadDiff(appState, appState.pathBuffer);
                 if (ImGui::MenuItem("Current Changes (Uncommitted)")) {
                     std::string out = appState.parser.getUncommittedChanges(appState.pathBuffer);
                     UpdateDiffContent(appState, out, "Uncommitted Changes");
                 }
                 ImGui::Separator();
                 if (ImGui::MenuItem("Create Patch from Current Changes")) {
                     std::string savePath = SaveFileDialog();
                     if (!savePath.empty()) {
                         std::string diff = appState.parser.getUncommittedChanges(appState.pathBuffer);
                         if (diff.empty()) {
                             appState.statusMessage = "No uncommitted changes to save";
                         } else {
                             std::ofstream out(savePath);
                             out << diff;
                             out.close();
                             appState.statusMessage = "Patch saved: " + savePath;
                         }
                     }
                 }
                 ImGui::EndMenu();
             }
             if (ImGui::BeginMenu("Patch")) {
                 if (ImGui::MenuItem("Apply All")) {
                     if (!appState.loadedPatchPath.empty()) {
                        ApplyResult result = appState.parser.applyPatchAll(appState.loadedPatchPath, appState.targetDirBuffer);
                        if (result.success) appState.statusMessage = "Applied all successfully.";
                        else {
                             appState.statusMessage = "Failed to apply patch.";
                             appState.lastOutput = result.message;
                             appState.showOutputModal = true;
                        }
                     }
                 }
                 if (ImGui::MenuItem("Download Patch (Save As)")) {
                      std::string savePath = SaveFileDialog();
                      if(!savePath.empty()) {
                          if (!appState.selectedCommitHashes.empty()) {
                              std::string fullPatch;
                              for (const auto& hash : appState.selectedCommitHashes) {
                                  fullPatch += appState.parser.getDiffForCommit(appState.pathBuffer, hash) + "\n";
                              }
                              std::ofstream out(savePath);
                              out << fullPatch;
                          } else {
                              appState.statusMessage = "Select commits to download patch.";
                          }
                      }
                 }
                 ImGui::EndMenu();
             }
             if (ImGui::BeginMenu("View")) {
                 if (ImGui::MenuItem("Dark Mode", nullptr, appState.isDarkMode)) {
                     appState.isDarkMode = !appState.isDarkMode;
                     SetupImGuiStyle(appState.isDarkMode);
                 }
                 if (ImGui::MenuItem("Color Settings")) appState.showColorSettings = true;
                 if (ImGui::MenuItem("Settings")) appState.showSettings = true;
                 ImGui::Separator();
                 if (ImGui::MenuItem("Unified View", nullptr, appState.viewMode == ViewMode::UNIFIED)) appState.viewMode = ViewMode::UNIFIED;
                 if (ImGui::MenuItem("Side-by-Side View", nullptr, appState.viewMode == ViewMode::SIDE_BY_SIDE)) appState.viewMode = ViewMode::SIDE_BY_SIDE;
                 ImGui::Separator();
                 if (ImGui::MenuItem("Go To Line", "Ctrl+G")) appState.showGoToLine = true;
                 if (ImGui::MenuItem("Find", "Ctrl+F")) appState.search.show = true;
                 ImGui::EndMenu();
             }
             ImGui::EndMenuBar();
        }
        
        // TOOLBAR
        float toolbarHeight = 70.0f;
        float footerHeight = 25.0f;
        ImGui::BeginChild("Toolbar", ImVec2(0, toolbarHeight), false);
        {
             ImGui::SetCursorPos(ImVec2(22, 12));
             ImGui::Text("Repo Path:");
             ImGui::SameLine();
             ImGui::SetNextItemWidth(300);
             ImGui::InputText("##Path", appState.pathBuffer, sizeof(appState.pathBuffer));
             ImGui::SameLine();
             if (ImGui::Button("...##BrowseRepo")) {
                 std::string path = SelectFolderDialog();
                 if(!path.empty()) LoadDiff(appState, path);
             }
             
             ImGui::SetCursorPos(ImVec2(16, 42));
             ImGui::Text("Target Dir:");
             ImGui::SameLine();
             ImGui::SetNextItemWidth(300);
             ImGui::InputText("##Target", appState.targetDirBuffer, sizeof(appState.targetDirBuffer));
             ImGui::SameLine();
             if (ImGui::Button("...##BrowseTarget")) {
                 std::string path = SelectFolderDialog();
                 if(!path.empty()) {
                     snprintf(appState.targetDirBuffer, sizeof(appState.targetDirBuffer), "%s", path.c_str());
                 }
             }
        }
        ImGui::EndChild();
        ImGui::Separator();
        
        float mainContentHeight = ImGui::GetWindowHeight() - toolbarHeight - footerHeight - 25;
        
        ImGui::BeginChild("MainContent", ImVec2(0, mainContentHeight));
        
        // Sidebar
        ImGui::BeginChild("Sidebar", ImVec2(appState.sidebarWidth, 0), true);
        {
            if (ImGui::BeginTabBar("SidebarTabs")) {
                // Auto Switch Logic
                ImGuiTabItemFlags fileTabFlags = 0;
                if (appState.sidebarMode == SidebarMode::FILES && appState.pendingSidebarSwitch) {
                    fileTabFlags = ImGuiTabItemFlags_SetSelected;
                    appState.pendingSidebarSwitch = false;
                }
                
                if (ImGui::BeginTabItem("Files", nullptr, fileTabFlags)) {
                    appState.sidebarMode = SidebarMode::FILES;
                    ImGui::TextDisabled("FILES (%d)", (int)appState.currentDiff.size());
                    ImGui::Separator();
                    RenderFileTree(appState, &appState.rootNode);
                    ImGui::EndTabItem();
                }
                if (ImGui::BeginTabItem("Commits")) {
                    appState.sidebarMode = SidebarMode::COMMITS;
                    ImGui::TextDisabled("HISTORY (%d)", (int)appState.commitList.size());
                    ImGui::Separator();
                    
                    if (ImGui::BeginTable("CommitsTable", 1, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY)) {
                        for (const auto& commit : appState.commitList) {
                            ImGui::TableNextRow();
                            ImGui::TableSetColumnIndex(0);
                            bool isSelected = false;
                             for(const auto& h : appState.selectedCommitHashes) if(h == commit.hash) isSelected = true;

                            char label[128];
                            snprintf(label, 128, "%s %s", commit.shortHash.c_str(), commit.message.c_str());
                            if (ImGui::Selectable(label, isSelected)) {
                                if (!ImGui::GetIO().KeyCtrl) appState.selectedCommitHashes.clear();
                                appState.selectedCommitHashes.push_back(commit.hash);
                                std::string diff = appState.parser.getDiffForCommit(appState.pathBuffer, commit.hash);
                                UpdateDiffContent(appState, diff, "Commit " + commit.shortHash);
                            }

                            // Context menu for commits
                            ImGui::PushID(commit.hash.c_str());
                            if (ImGui::BeginPopupContextItem()) {
                                if (ImGui::MenuItem("Create Patch File")) {
                                    std::string savePath = SaveFileDialog();
                                    if (!savePath.empty()) {
                                        std::string diff = appState.parser.getDiffForCommit(appState.pathBuffer, commit.hash);
                                        std::ofstream out(savePath);
                                        out << diff;
                                        out.close();
                                        appState.statusMessage = "Patch saved for commit " + commit.shortHash;
                                    }
                                }
                                if (ImGui::MenuItem("Upload to Pastebin/Gist...")) {
                                    appState.selectedCommitHashes.clear();
                                    appState.selectedCommitHashes.push_back(commit.hash);
                                    appState.showUploadDialog = true;
                                    appState.uploadResultUrl.clear();
                                    appState.uploadErrorMessage.clear();
                                }
                                ImGui::EndPopup();
                            }
                            ImGui::PopID();
                        }
                        ImGui::EndTable();
                    }
                    ImGui::EndTabItem();
                }
                if (ImGui::BeginTabItem("Diffs")) {
                    appState.sidebarMode = SidebarMode::DIFFS;
                    RefreshPatchList(appState); 
                    ImGui::TextDisabled("DIFF FILES (%d)", (int)appState.availablePatches.size());
                    ImGui::Separator();
                    if (ImGui::BeginTable("DiffsTable", 1, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY)) {
                        for (const auto& patch : appState.availablePatches) {
                            ImGui::TableNextRow();
                            ImGui::TableSetColumnIndex(0);
                            if (ImGui::Selectable(patch.c_str(), false)) {
                                std::string fullPath = std::string(appState.pathBuffer) + "/" + patch;
                                LoadDiff(appState, fullPath);
                            }

                            // Context menu for diff files
                            ImGui::PushID(patch.c_str());
                            if (ImGui::BeginPopupContextItem()) {
                                if (ImGui::MenuItem("Upload to Pastebin/Gist...")) {
                                    std::string fullPath = std::string(appState.pathBuffer) + "/" + patch;
                                    appState.loadedPatchPath = fullPath;
                                    appState.showUploadDialog = true;
                                    appState.uploadResultUrl.clear();
                                    appState.uploadErrorMessage.clear();
                                }
                                ImGui::EndPopup();
                            }
                            ImGui::PopID();
                        }
                        ImGui::EndTable();
                    }
                    ImGui::EndTabItem();
                }
                ImGui::EndTabBar();
            }
        }
        ImGui::EndChild();
        
        ImGui::SameLine();
        
        // Diff View
        ImGui::BeginChild("DiffView", ImVec2(0,0), false);
        {
            if (appState.selectedFile) {
                const DiffFile& file = *appState.selectedFile;
                
                // Header
                ImGui::BeginChild("FileHeader", ImVec2(0, 40), false);
                ImGui::SetCursorPos(ImVec2(10, 8));
                if (RenderApplyButton("Apply This File")) {
                     if (!appState.loadedPatchPath.empty()) {
                         std::string relPath = file.newName; 
                         ApplyResult result = appState.parser.applyPatchFile(appState.loadedPatchPath, appState.targetDirBuffer, relPath);
                         if (result.success) appState.statusMessage = "Applied " + relPath;
                         else {
                             appState.statusMessage = "Failed to apply " + relPath;
                             appState.lastOutput = result.message;
                             appState.showOutputModal = true;
                         }
                     } else {
                         appState.statusMessage = "No patch file loaded.";
                     }
                }
                ImGui::SameLine();
                ImGui::TextColored(ImVec4(0.4f, 0.8f, 1.0f, 1.0f), "%s", file.newName.c_str());
                ImGui::SameLine();
                ImGui::TextDisabled("(+%d / -%d)", file.additions, file.deletions);
                
                // Search
                if (appState.search.show) {
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(200);
                    if (ImGui::InputText("Find", appState.search.buffer, sizeof(appState.search.buffer), ImGuiInputTextFlags_EnterReturnsTrue)) {
                        PerformSearch(appState, file);
                        if (!appState.search.matchLineIndices.empty()) {
                            appState.search.currentMatchIndex = (appState.search.currentMatchIndex + 1) % appState.search.matchLineIndices.size();
                            appState.scrollToLine = true;
                            appState.scrollToLineIndex = appState.search.matchLineIndices[appState.search.currentMatchIndex];
                        }
                    }
                    if (ImGui::IsItemEdited()) PerformSearch(appState, file);
                    
                    ImGui::SameLine();
                    if (ImGui::Button("X")) {
                        appState.search.buffer[0] = 0;
                        PerformSearch(appState, file);
                    }
                    
                    if (!appState.search.matchLineIndices.empty()) {
                        ImGui::SameLine();
                        ImGui::Text("%d/%d", appState.search.currentMatchIndex + 1, (int)appState.search.matchLineIndices.size());
                        ImGui::SameLine();
                        if (ImGui::ArrowButton("NextMatch", ImGuiDir_Right)) {
                            appState.search.currentMatchIndex = (appState.search.currentMatchIndex + 1) % appState.search.matchLineIndices.size();
                            appState.scrollToLine = true;
                            appState.scrollToLineIndex = appState.search.matchLineIndices[appState.search.currentMatchIndex];
                        }
                    }
                }
                
                ImGui::EndChild();
                ImGui::Separator();
                
                // Content
                ImGui::BeginChild("FileContent");
                if (appState.viewMode == ViewMode::UNIFIED)
                    RenderUnifiedView(appState, file);
                else
                    RenderSideBySideView(appState, file);
                ImGui::EndChild();
                
            } else {
                float winWidth = ImGui::GetWindowWidth();
                float winHeight = ImGui::GetWindowHeight();
                ImGui::SetCursorPos(ImVec2(winWidth * 0.5f - 150, winHeight * 0.5f - 10));
                ImGui::TextDisabled("Select a file or commit to view diff");
            }
        }
        ImGui::EndChild(); 
        ImGui::EndChild(); 
        
        // Footer
        ImGui::Separator();
        ImGui::BeginChild("Footer", ImVec2(0, 0), false);
        ImGui::Text("Status: %s", appState.statusMessage.c_str());
        ImGui::SameLine();
        ImGui::TextDisabled("| Mode: %s", appState.viewMode == ViewMode::UNIFIED ? "Unified" : "Side-by-Side");
        if (appState.selectedFile) {
            ImGui::SameLine();
            ImGui::TextDisabled("| File: %s", appState.selectedFile->newName.c_str());
        }
        ImGui::EndChild();
        
        // Modals
        if (appState.showOutputModal) ImGui::OpenPopup("Operation Result");
        if (ImGui::BeginPopupModal("Operation Result", &appState.showOutputModal, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::Text("Command Output:");
            ImGui::Separator();
            ImGui::BeginChild("OutputScroll", ImVec2(500, 300), true);
            ImGui::TextWrapped("%s", appState.lastOutput.c_str());
            ImGui::EndChild();
            ImGui::Separator();
            if (ImGui::Button("Close", ImVec2(120, 0))) {
                appState.showOutputModal = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Copy", ImVec2(120, 0))) glfwSetClipboardString(window, appState.lastOutput.c_str());
            ImGui::EndPopup();
        }
        
        if (appState.showGoToLine) ImGui::OpenPopup("Go To Line");
        if (ImGui::BeginPopupModal("Go To Line", &appState.showGoToLine, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::InputInt("Line Number", &appState.goToLineTarget);
            if (ImGui::Button("Go", ImVec2(120, 0)) || ImGui::IsKeyPressed(ImGuiKey_Enter)) {
                appState.scrollToLine = true;
                appState.scrollToLineIndex = appState.goToLineTarget; 
                appState.showGoToLine = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel", ImVec2(120, 0))) {
                appState.showGoToLine = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        
        if (appState.showColorSettings) ImGui::OpenPopup("Color Settings");
        if (ImGui::BeginPopupModal("Color Settings", &appState.showColorSettings, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::ColorEdit4("Addition Bg", (float*)&appState.colors.addition);
            ImGui::ColorEdit4("Deletion Bg", (float*)&appState.colors.deletion);
            ImGui::ColorEdit4("Addition Text", (float*)&appState.colors.additionText);
            ImGui::ColorEdit4("Deletion Text", (float*)&appState.colors.deletionText);
            ImGui::ColorEdit4("Header Bg", (float*)&appState.colors.headerBg);
            if (ImGui::Button("Close", ImVec2(120, 0))) {
                appState.showColorSettings = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }

        // Settings Dialog
        if (appState.showSettings) ImGui::OpenPopup("Settings");
        if (ImGui::BeginPopupModal("Settings", &appState.showSettings, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::Text("Display Settings");
            ImGui::Separator();

            // Font Size
            ImGui::SliderFloat("Font Size", &appState.fontSize, 10.0f, 32.0f, "%.0f");

            // Context Lines
            ImGui::SliderInt("Context Lines", &appState.contextLines, 0, 10);
            ImGui::TextDisabled("Number of unchanged lines shown around changes");

            ImGui::Spacing();
            ImGui::Text("Line Number Mode");
            const char* lineNumModes[] = { "None", "Absolute", "Relative" };
            int lineNumMode = static_cast<int>(appState.lineNumberMode);
            if (ImGui::Combo("##LineNumMode", &lineNumMode, lineNumModes, 3)) {
                appState.lineNumberMode = static_cast<LineNumberMode>(lineNumMode);
            }

            ImGui::Spacing();
            ImGui::Text("Alignment Mode");
            const char* alignModes[] = { "Left", "Center" };
            int alignMode = static_cast<int>(appState.alignMode);
            if (ImGui::Combo("##AlignMode", &alignMode, alignModes, 2)) {
                appState.alignMode = static_cast<AlignMode>(alignMode);
            }

            ImGui::Spacing();
            ImGui::Text("Display Mode");
            const char* completeModes[] = { "Compact (Changes Only)", "Full (With Context)" };
            int completeMode = static_cast<int>(appState.completeMode);
            if (ImGui::Combo("##CompleteMode", &completeMode, completeModes, 2)) {
                appState.completeMode = static_cast<CompleteMode>(completeMode);
            }

            ImGui::Spacing();
            ImGui::Text("Highlight Mode");
            const char* highlightModes[] = { "Syntax", "Diff Only", "None" };
            int highlightMode = static_cast<int>(appState.highlightMode);
            if (ImGui::Combo("##HighlightMode", &highlightMode, highlightModes, 3)) {
                appState.highlightMode = static_cast<HighlightMode>(highlightMode);
            }

            ImGui::Spacing();
            ImGui::Separator();

            if (ImGui::Button("Apply", ImVec2(120, 0))) {
                // Apply font size
                ImGuiIO& io = ImGui::GetIO();
                if (io.Fonts->Fonts.Size > 0) {
                    io.FontGlobalScale = appState.fontSize / 16.0f;
                }
                appState.statusMessage = "Settings applied";
            }
            ImGui::SameLine();
            if (ImGui::Button("Close", ImVec2(120, 0))) {
                appState.showSettings = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }

        // Upload Dialog
        if (appState.showUploadDialog) ImGui::OpenPopup("Upload Diff");
        if (ImGui::BeginPopupModal("Upload Diff", &appState.showUploadDialog, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::Text("Select upload service:");
            ImGui::Separator();

            const char* services[] = { "Pastebin", "Paste2 (dpaste.com)", "GitHub Gist" };
            ImGui::Combo("Service", &appState.uploadServiceIndex, services, 3);

            ImGui::Spacing();
            ImGui::Separator();

            // Service-specific options
            if (appState.uploadServiceIndex == 0) { // Pastebin
                ImGui::Text("Pastebin Configuration:");
                ImGui::InputText("API Key", appState.uploadApiKey, sizeof(appState.uploadApiKey));
                ImGui::InputText("Title (optional)", appState.uploadTitle, sizeof(appState.uploadTitle));
                ImGui::TextDisabled("Get your API key from: https://pastebin.com/doc_api");
            }
            else if (appState.uploadServiceIndex == 1) { // Paste2
                ImGui::Text("Paste2/dpaste Configuration:");
                ImGui::InputText("Title (optional)", appState.uploadTitle, sizeof(appState.uploadTitle));
                ImGui::TextDisabled("No API key required. Expires in 7 days.");
            }
            else if (appState.uploadServiceIndex == 2) { // GitHub Gist
                ImGui::Text("GitHub Gist Configuration:");
                ImGui::InputText("Access Token", appState.uploadApiKey, sizeof(appState.uploadApiKey));
                ImGui::InputText("Filename", appState.uploadGistFilename, sizeof(appState.uploadGistFilename));
                ImGui::InputText("Description (optional)", appState.uploadGistDescription, sizeof(appState.uploadGistDescription));
                ImGui::Checkbox("Public Gist", &appState.uploadGistPublic);
                ImGui::TextDisabled("Create token at: https://github.com/settings/tokens");
                ImGui::TextDisabled("Required scope: gist");
            }

            ImGui::Spacing();
            ImGui::Separator();

            // Upload result
            if (!appState.uploadResultUrl.empty()) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.4f, 0.8f, 0.4f, 1.0f));
                ImGui::Text("Upload successful!");
                ImGui::PopStyleColor();
                ImGui::Text("URL: %s", appState.uploadResultUrl.c_str());
                if (ImGui::Button("Copy URL", ImVec2(120, 0))) {
                    glfwSetClipboardString(window, appState.uploadResultUrl.c_str());
                    appState.statusMessage = "URL copied to clipboard";
                }
            }

            if (!appState.uploadErrorMessage.empty()) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.8f, 0.4f, 0.4f, 1.0f));
                ImGui::Text("Upload failed!");
                ImGui::TextWrapped("%s", appState.uploadErrorMessage.c_str());
                ImGui::PopStyleColor();
            }

            ImGui::Spacing();

            // Buttons
            if (appState.uploadInProgress) {
                ImGui::Text("Uploading...");
            } else {
                if (ImGui::Button("Upload", ImVec2(120, 0))) {
                    // Get current diff content
                    std::string diffContent;
                    if (!appState.selectedCommitHashes.empty()) {
                        for (const auto& hash : appState.selectedCommitHashes) {
                            diffContent += appState.parser.getDiffForCommit(appState.pathBuffer, hash) + "\n";
                        }
                    } else if (!appState.loadedPatchPath.empty()) {
                        diffContent = appState.parser.readDiffFile(appState.loadedPatchPath);
                    } else {
                        diffContent = appState.parser.executeGitDiff(appState.pathBuffer);
                    }

                    if (diffContent.empty()) {
                        appState.uploadErrorMessage = "No diff content to upload";
                    } else {
                        appState.uploadInProgress = true;
                        appState.uploadResultUrl.clear();
                        appState.uploadErrorMessage.clear();

                        UploadResult result;
                        if (appState.uploadServiceIndex == 0) {
                            result = appState.uploader.uploadToPastebin(diffContent, appState.uploadApiKey, appState.uploadTitle);
                        } else if (appState.uploadServiceIndex == 1) {
                            result = appState.uploader.uploadToPaste2(diffContent, appState.uploadTitle);
                        } else if (appState.uploadServiceIndex == 2) {
                            result = appState.uploader.uploadToGist(diffContent, appState.uploadApiKey,
                                appState.uploadGistFilename, appState.uploadGistDescription, appState.uploadGistPublic);
                        }

                        appState.uploadInProgress = false;

                        if (result.success) {
                            appState.uploadResultUrl = result.url;
                            appState.statusMessage = "Upload successful: " + result.url;
                        } else {
                            appState.uploadErrorMessage = result.errorMessage;
                            appState.statusMessage = "Upload failed: " + result.errorMessage;
                        }
                    }
                }
                ImGui::SameLine();
                if (ImGui::Button("Close", ImVec2(120, 0))) {
                    appState.showUploadDialog = false;
                    ImGui::CloseCurrentPopup();
                }
            }

            ImGui::EndPopup();
        }

        ImGui::End(); // MainHost

        ImGui::Render();
        int display_w, display_h;
        glfwGetFramebufferSize(window, &display_w, &display_h);
        glViewport(0, 0, display_w, display_h);
        
        ImVec4 clear_color = appState.isDarkMode ? ImVec4(0.1f, 0.1f, 0.1f, 1.00f) : ImVec4(0.9f, 0.9f, 0.9f, 1.0f);
        glClearColor(clear_color.x * clear_color.w, clear_color.y * clear_color.w, clear_color.z * clear_color.w, clear_color.w);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

        glfwSwapBuffers(window);
    }

#ifdef _WIN32
    CoUninitialize();
#endif

    FileTreeBuilder::cleanupTree(appState.rootNode);
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();

    glfwDestroyWindow(window);
    glfwTerminate();

    return 0;
}
