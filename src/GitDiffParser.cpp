#include "GitDiffParser.h"
#include <sstream>
#include <cstdio>
#include <array>
#include <regex>
#include <fstream>
#include <filesystem>
#include <algorithm>

#ifdef _WIN32
#define POPEN _popen
#define PCLOSE _pclose
#else
#define POPEN popen
#define PCLOSE pclose
#endif

static std::string ExecuteCommand(const std::string& cmd) {
    std::array<char, 128> buffer;
    std::string result;
    std::unique_ptr<FILE, decltype(&PCLOSE)> pipe(POPEN(cmd.c_str(), "r"), PCLOSE);
    if (!pipe) {
        return "";
    }
    while (fgets(buffer.data(), static_cast<int>(buffer.size()), pipe.get()) != nullptr) {
        result += buffer.data();
    }
    return result;
}

// Helper to execute command and return success + output (capturing stderr)
static ApplyResult ExecuteApplyCommand(const std::string& cmd) {
    // Redirect stderr to stdout to capture error messages
    std::string cmdWithStderr = cmd + " 2>&1";
    std::string output = ExecuteCommand(cmdWithStderr);
    
    // Simple heuristic: if output contains "error:" or "fail", it might be a failure, 
    // but we really should check the exit code. 
    // POPEN/PCLOSE doesn't easily give exit code in a cross-platform standard way compatible with how we use it.
    // However, git apply usually outputs nothing on success (or just statistics if --stat).
    // If there is "error:" in output, it failed.
    
    bool hasError = (output.find("error:") != std::string::npos) || (output.find("fatal:") != std::string::npos) || (output.find("patch failed") != std::string::npos);
    
    return { !hasError, output };
}

std::string GitDiffParser::executeGitDiff(const std::string& path) {
    return ExecuteCommand("git -C \"" + path + "\" diff HEAD");
}

std::string GitDiffParser::getUncommittedChanges(const std::string& path) {
    return ExecuteCommand("git -C \"" + path + "\" diff HEAD"); 
}

std::string GitDiffParser::readDiffFile(const std::string& filepath) {
    std::ifstream file(filepath);
    if (!file.is_open()) {
        return "";
    }
    std::stringstream buffer;
    buffer << file.rdbuf();
    return buffer.str();
}

std::vector<GitCommit> GitDiffParser::getCommits(const std::string& path, int maxCount) {
    std::vector<GitCommit> commits;
    std::string cmd = "git -C \"" + path + "\" log -n " + std::to_string(maxCount) + " --pretty=format:\"%H|%h|%an|%ad|%s\"";
    std::string output = ExecuteCommand(cmd);
    
    std::stringstream ss(output);
    std::string line;
    while (std::getline(ss, line)) {
        if (line.empty()) continue;
        
        GitCommit c;
        std::stringstream lss(line);
        std::string segment;
        
        std::getline(lss, c.hash, '|');
        std::getline(lss, c.shortHash, '|');
        std::getline(lss, c.author, '|');
        std::getline(lss, c.date, '|');
        std::getline(lss, c.message, '|');
        
        commits.push_back(c);
    }
    return commits;
}

std::string GitDiffParser::getDiffForCommit(const std::string& path, const std::string& hash) {
    return ExecuteCommand("git -C \"" + path + "\" show " + hash);
}

std::string GitDiffParser::getDiffForRange(const std::string& path, const std::string& hashStart, const std::string& hashEnd) {
    return ExecuteCommand("git -C \"" + path + "\" diff " + hashStart + " " + hashEnd);
}

ApplyResult GitDiffParser::applyPatchAll(const std::string& patchPath, const std::string& targetDir) {
    // --verbose to get more info if needed, but user just wants error details
    std::string cmd = "git -C \"" + targetDir + "\" apply --verbose --ignore-space-change --ignore-whitespace \"" + patchPath + "\"";
    return ExecuteApplyCommand(cmd);
}

ApplyResult GitDiffParser::applyPatchFile(const std::string& patchPath, const std::string& targetDir, const std::string& relativeFilePath) {
    std::string cmd = "git -C \"" + targetDir + "\" apply --verbose --ignore-space-change --ignore-whitespace --include=\"" + relativeFilePath + "\" \"" + patchPath + "\"";
    return ExecuteApplyCommand(cmd);
}

ApplyResult GitDiffParser::applyPatchHunk(const std::string& targetDir, const DiffFile& file, const DiffHunk& hunk) {
    std::string tempPatch = "temp_hunk.patch";
    std::ofstream out(tempPatch);
    if (!out.is_open()) return { false, "Failed to create temporary patch file." };

    out << "diff --git a/" << file.oldName << " b/" << file.newName << "\n";
    out << "--- a/" << file.oldName << "\n";
    out << "+++ b/" << file.newName << "\n";
    out << hunk.header << "\n";
    for (const auto& line : hunk.lines) {
        out << line.content << "\n";
    }
    out.close();

    // --recount is useful if hunk offsets are slightly off
    std::string cmd = "git -C \"" + targetDir + "\" apply --verbose --ignore-space-change --ignore-whitespace \"" + tempPatch + "\"";
    ApplyResult result = ExecuteApplyCommand(cmd);
    
    std::filesystem::remove(tempPatch);
    return result;
}

std::vector<DiffFile> GitDiffParser::parseDiff(const std::string& diffOutput) {
    std::vector<DiffFile> files;
    std::stringstream ss(diffOutput);
    std::string line;

    DiffFile* currentFile = nullptr;
    DiffHunk* currentHunk = nullptr;

    int oldLineCounter = 0;
    int newLineCounter = 0;

    std::regex hunkHeaderRegex(R"(@@ -(\d+)(?:,(\d+))? \+(\d+)(?:,(\d+))? @@.*)");

    while (std::getline(ss, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }

        if (line.rfind("diff --git", 0) == 0) {
            files.emplace_back();
            currentFile = &files.back();
            currentHunk = nullptr;
        } 
        else if (line.rfind("--- ", 0) == 0) {
            if (currentFile) {
                if (line.find("/dev/null") != std::string::npos)
                    currentFile->oldName = "/dev/null";
                else if (line.rfind("--- a/", 0) == 0)
                    currentFile->oldName = line.substr(6);
                else
                    currentFile->oldName = line.substr(4);
            }
        }
        else if (line.rfind("+++ ", 0) == 0) {
            if (currentFile) {
                if (line.find("/dev/null") != std::string::npos)
                    currentFile->newName = "/dev/null";
                else if (line.rfind("+++ b/", 0) == 0)
                    currentFile->newName = line.substr(6);
                else
                    currentFile->newName = line.substr(4);
            }
        }
        else if (line.rfind("@@", 0) == 0) {
            if (!currentFile) {
                files.emplace_back();
                currentFile = &files.back();
                currentFile->oldName = "Unknown";
                currentFile->newName = "Unknown";
            }
            
            if (currentFile) {
                currentFile->hunks.emplace_back();
                currentHunk = &currentFile->hunks.back();
                currentHunk->header = line;

                std::smatch match;
                if (std::regex_search(line, match, hunkHeaderRegex)) {
                     oldLineCounter = std::stoi(match[1]);
                     newLineCounter = std::stoi(match[3]);
                }
            }
        }
        else if (currentHunk) {
            DiffLine diffLine;
            diffLine.content = line;
            
            if (!line.empty()) {
                char firstChar = line[0];
                if (firstChar == '+') {
                    diffLine.type = DiffLineType::ADDITION;
                    diffLine.newLineNum = newLineCounter++;
                    if(currentFile) currentFile->additions++;
                } else if (firstChar == '-') {
                    diffLine.type = DiffLineType::DELETION;
                    diffLine.oldLineNum = oldLineCounter++;
                    if(currentFile) currentFile->deletions++;
                } else if (firstChar == ' ') {
                    diffLine.type = DiffLineType::CONTEXT;
                    diffLine.oldLineNum = oldLineCounter++;
                    diffLine.newLineNum = newLineCounter++;
                } else if (firstChar == '\\') {
                    diffLine.type = DiffLineType::HEADER;
                } else {
                     diffLine.type = DiffLineType::HEADER;
                }
            } else {
                 diffLine.type = DiffLineType::CONTEXT;
                 diffLine.oldLineNum = oldLineCounter++;
                 diffLine.newLineNum = newLineCounter++;
            }
            currentHunk->lines.push_back(diffLine);
        }
    }

    return files;
}
