#pragma once
#include <string>
#include <vector>
#include <iostream>
#include <memory>

struct ApplyResult {
    bool success;
    std::string message;
};

enum class DiffLineType {
    CONTEXT,
    ADDITION,
    DELETION,
    HEADER
};

struct DiffLine {
    DiffLineType type;
    std::string content;
    int oldLineNum = -1;
    int newLineNum = -1;
};

struct DiffHunk {
    std::string header;
    std::vector<DiffLine> lines;
};

struct DiffFile {
    std::string oldName;
    std::string newName;
    std::vector<DiffHunk> hunks;
    // Metadata
    int additions = 0;
    int deletions = 0;
};

struct GitCommit {
    std::string hash;
    std::string shortHash;
    std::string message;
    std::string author;
    std::string date;
};

class GitDiffParser {
public:
    std::vector<DiffFile> parseDiff(const std::string& diffOutput);
    std::string executeGitDiff(const std::string& path = ".");
    std::string getUncommittedChanges(const std::string& path);
    std::string readDiffFile(const std::string& filepath);
    
    // Commit History
    std::vector<GitCommit> getCommits(const std::string& path, int maxCount = 50);
    std::string getDiffForCommit(const std::string& path, const std::string& hash);
    std::string getDiffForRange(const std::string& path, const std::string& hashStart, const std::string& hashEnd);
    
    // Apply operations
    ApplyResult applyPatchAll(const std::string& patchPath, const std::string& targetDir);
    ApplyResult applyPatchFile(const std::string& patchPath, const std::string& targetDir, const std::string& relativeFilePath);
    ApplyResult applyPatchHunk(const std::string& targetDir, const DiffFile& file, const DiffHunk& hunk);
};
