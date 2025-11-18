#pragma once
#include "GitDiffParser.h"
#include <map>
#include <string>
#include <vector>

struct FileNode {
    std::string name;
    std::string fullPath;
    bool isDirectory = false;
    std::map<std::string, FileNode*> children;
    const DiffFile* diffFile = nullptr; // Pointer to the actual diff data if it's a file
    
    // Helper for sorting/display
    std::vector<FileNode*> sortedChildren; 
    
    // Aggregated stats
    int totalAdditions = 0;
    int totalDeletions = 0;
};

class FileTreeBuilder {
public:
    static FileNode buildTree(const std::vector<DiffFile>& files);
    static void cleanupTree(FileNode& root);
    
private:
    static void insertFile(FileNode& root, const DiffFile& file);
    static void aggregateStats(FileNode& node);
};
