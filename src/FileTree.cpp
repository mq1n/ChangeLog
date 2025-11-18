#include "FileTree.h"
#include <sstream>
#include <algorithm>

void FileTreeBuilder::insertFile(FileNode& root, const DiffFile& file) {
    std::string path = file.newName; // Use new name for display
    if (path == "/dev/null") path = file.oldName;
    
    std::stringstream ss(path);
    std::string segment;
    FileNode* currentNode = &root;
    
    std::vector<std::string> parts;
    while (std::getline(ss, segment, '/')) {
        parts.push_back(segment);
    }

    for (size_t i = 0; i < parts.size(); ++i) {
        const std::string& part = parts[i];
        bool isLast = (i == parts.size() - 1);
        
        if (currentNode->children.find(part) == currentNode->children.end()) {
            FileNode* newNode = new FileNode();
            newNode->name = part;
            newNode->isDirectory = !isLast;
            newNode->fullPath = (currentNode->fullPath.empty() ? "" : currentNode->fullPath + "/") + part;
            currentNode->children[part] = newNode;
            currentNode->sortedChildren.push_back(newNode);
        }
        currentNode = currentNode->children[part];
    }
    
    currentNode->diffFile = &file;
    // Don't set stats here yet, we will aggregate later
}

void FileTreeBuilder::aggregateStats(FileNode& node) {
    node.totalAdditions = 0;
    node.totalDeletions = 0;
    
    if (!node.isDirectory && node.diffFile) {
        node.totalAdditions = node.diffFile->additions;
        node.totalDeletions = node.diffFile->deletions;
    }
    
    for (auto* child : node.sortedChildren) {
        aggregateStats(*child);
        node.totalAdditions += child->totalAdditions;
        node.totalDeletions += child->totalDeletions;
    }
}

FileNode FileTreeBuilder::buildTree(const std::vector<DiffFile>& files) {
    FileNode root;
    root.name = "root";
    root.isDirectory = true;
    
    for (const auto& file : files) {
        insertFile(root, file);
    }
    
    // Aggregate stats
    aggregateStats(root);
    
    // Sort logic
    auto sortFunc = [](FileNode* a, FileNode* b) {
        if (a->isDirectory != b->isDirectory)
            return a->isDirectory > b->isDirectory;
        return a->name < b->name;
    };
    
    std::vector<FileNode*> nodesToProcess;
    nodesToProcess.push_back(&root);
    
    size_t idx = 0;
    while(idx < nodesToProcess.size()) {
        FileNode* node = nodesToProcess[idx++];
        std::sort(node->sortedChildren.begin(), node->sortedChildren.end(), sortFunc);
        for (auto* child : node->sortedChildren) {
            if (child->isDirectory) {
                nodesToProcess.push_back(child);
            }
        }
    }

    return root;
}

void FileTreeBuilder::cleanupTree(FileNode& root) {
    for (auto& pair : root.children) {
        cleanupTree(*pair.second);
        delete pair.second;
    }
    root.children.clear();
    root.sortedChildren.clear();
}
