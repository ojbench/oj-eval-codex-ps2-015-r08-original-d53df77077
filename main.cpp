#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>

namespace {

constexpr const char *META_FILE = "storage.meta";
constexpr const char *NODE_FILE = "storage.nodes";
constexpr std::uint32_t MAGIC = 0x53544f52u;
constexpr int KEY_SIZE = 65;

struct Meta {
  std::uint32_t magic;
  std::uint32_t root;
  std::uint32_t free_head;
  std::uint32_t next_id;
  std::uint32_t rng_state;
};

struct Node {
  char key[KEY_SIZE];
  std::int32_t value;
  std::uint32_t priority;
  std::uint32_t left;
  std::uint32_t right;
};

class FileTreap {
public:
  FileTreap() { open_files(); }

  ~FileTreap() {
    flush_meta();
    if (meta_file_ != nullptr) {
      std::fclose(meta_file_);
    }
    if (node_file_ != nullptr) {
      std::fclose(node_file_);
    }
  }

  void insert(const std::string &key, int value) {
    if (contains(meta_.root, key.c_str(), value)) {
      return;
    }
    Node fresh{};
    std::memset(fresh.key, 0, sizeof(fresh.key));
    std::memcpy(fresh.key, key.c_str(), key.size());
    fresh.value = value;
    fresh.priority = next_random();
    fresh.left = 0;
    fresh.right = 0;
    const std::uint32_t node_id = allocate_node(fresh);
    meta_.root = insert_node(meta_.root, node_id);
  }

  void erase(const std::string &key, int value) {
    meta_.root = erase_node(meta_.root, key.c_str(), value);
  }

  void find(const std::string &key) {
    bool first = true;
    find_and_print(meta_.root, key.c_str(), first);
    if (first) {
      std::cout << "null";
    }
    std::cout << '\n';
  }

private:
  FILE *meta_file_ = nullptr;
  FILE *node_file_ = nullptr;
  Meta meta_{};

  static int compare_pair(const char *lhs_key, int lhs_value, const char *rhs_key,
                          int rhs_value) {
    const int key_cmp = std::strcmp(lhs_key, rhs_key);
    if (key_cmp != 0) {
      return key_cmp;
    }
    if (lhs_value < rhs_value) {
      return -1;
    }
    if (lhs_value > rhs_value) {
      return 1;
    }
    return 0;
  }

  static int compare_key_only(const char *lhs_key, const char *rhs_key) {
    return std::strcmp(lhs_key, rhs_key);
  }

  void open_files() {
    meta_file_ = std::fopen(META_FILE, "r+b");
    if (meta_file_ == nullptr) {
      meta_file_ = std::fopen(META_FILE, "w+b");
    }
    node_file_ = std::fopen(NODE_FILE, "r+b");
    if (node_file_ == nullptr) {
      node_file_ = std::fopen(NODE_FILE, "w+b");
    }
    static char meta_buffer[1 << 16];
    static char node_buffer[1 << 20];
    std::setvbuf(meta_file_, meta_buffer, _IOFBF, sizeof(meta_buffer));
    std::setvbuf(node_file_, node_buffer, _IOFBF, sizeof(node_buffer));

    std::rewind(meta_file_);
    const std::size_t read_count = std::fread(&meta_, sizeof(Meta), 1, meta_file_);
    if (read_count != 1 || meta_.magic != MAGIC) {
      meta_.magic = MAGIC;
      meta_.root = 0;
      meta_.free_head = 0;
      meta_.next_id = 1;
      meta_.rng_state = 2463534242u;
      flush_meta();
    }
  }

  void flush_meta() {
    std::rewind(meta_file_);
    std::fwrite(&meta_, sizeof(Meta), 1, meta_file_);
    std::fflush(meta_file_);
    std::fflush(node_file_);
  }

  static long long node_offset(std::uint32_t id) {
    return static_cast<long long>(id - 1) * static_cast<long long>(sizeof(Node));
  }

  Node read_node(std::uint32_t id) {
    Node node{};
    std::fseek(node_file_, node_offset(id), SEEK_SET);
    const std::size_t read_count = std::fread(&node, sizeof(Node), 1, node_file_);
    if (read_count != 1) {
      std::memset(&node, 0, sizeof(node));
    }
    return node;
  }

  void write_node(std::uint32_t id, const Node &node) {
    std::fseek(node_file_, node_offset(id), SEEK_SET);
    std::fwrite(&node, sizeof(Node), 1, node_file_);
  }

  std::uint32_t next_random() {
    meta_.rng_state ^= meta_.rng_state << 13;
    meta_.rng_state ^= meta_.rng_state >> 17;
    meta_.rng_state ^= meta_.rng_state << 5;
    return meta_.rng_state;
  }

  std::uint32_t allocate_node(const Node &node) {
    if (meta_.free_head != 0) {
      const std::uint32_t id = meta_.free_head;
      Node free_node = read_node(id);
      meta_.free_head = free_node.left;
      write_node(id, node);
      return id;
    }
    const std::uint32_t id = meta_.next_id++;
    write_node(id, node);
    return id;
  }

  void release_node(std::uint32_t id) {
    Node node = read_node(id);
    node.left = meta_.free_head;
    node.right = 0;
    write_node(id, node);
    meta_.free_head = id;
  }

  std::uint32_t rotate_left(std::uint32_t root_id) {
    Node root = read_node(root_id);
    const std::uint32_t pivot_id = root.right;
    Node pivot = read_node(pivot_id);
    root.right = pivot.left;
    pivot.left = root_id;
    write_node(root_id, root);
    write_node(pivot_id, pivot);
    return pivot_id;
  }

  std::uint32_t rotate_right(std::uint32_t root_id) {
    Node root = read_node(root_id);
    const std::uint32_t pivot_id = root.left;
    Node pivot = read_node(pivot_id);
    root.left = pivot.right;
    pivot.right = root_id;
    write_node(root_id, root);
    write_node(pivot_id, pivot);
    return pivot_id;
  }

  std::uint32_t insert_node(std::uint32_t root_id, std::uint32_t node_id) {
    if (root_id == 0) {
      return node_id;
    }

    Node root = read_node(root_id);
    Node fresh = read_node(node_id);
    const int cmp = compare_pair(fresh.key, fresh.value, root.key, root.value);

    if (cmp < 0) {
      root.left = insert_node(root.left, node_id);
      write_node(root_id, root);
      Node child = read_node(root.left);
      if (child.priority > root.priority) {
        return rotate_right(root_id);
      }
      return root_id;
    }

    root.right = insert_node(root.right, node_id);
    write_node(root_id, root);
    Node child = read_node(root.right);
    if (child.priority > root.priority) {
      return rotate_left(root_id);
    }
    return root_id;
  }

  bool contains(std::uint32_t root_id, const char *key, int value) {
    while (root_id != 0) {
      Node root = read_node(root_id);
      const int cmp = compare_pair(key, value, root.key, root.value);
      if (cmp == 0) {
        return true;
      }
      root_id = (cmp < 0 ? root.left : root.right);
    }
    return false;
  }

  std::uint32_t erase_node(std::uint32_t root_id, const char *key, int value) {
    if (root_id == 0) {
      return 0;
    }

    Node root = read_node(root_id);
    const int cmp = compare_pair(key, value, root.key, root.value);
    if (cmp < 0) {
      root.left = erase_node(root.left, key, value);
      write_node(root_id, root);
      return root_id;
    }
    if (cmp > 0) {
      root.right = erase_node(root.right, key, value);
      write_node(root_id, root);
      return root_id;
    }

    if (root.left == 0) {
      const std::uint32_t right = root.right;
      release_node(root_id);
      return right;
    }
    if (root.right == 0) {
      const std::uint32_t left = root.left;
      release_node(root_id);
      return left;
    }

    Node left = read_node(root.left);
    Node right = read_node(root.right);
    if (left.priority > right.priority) {
      const std::uint32_t new_root = rotate_right(root_id);
      Node rotated = read_node(new_root);
      rotated.right = erase_node(rotated.right, key, value);
      write_node(new_root, rotated);
      return new_root;
    }

    const std::uint32_t new_root = rotate_left(root_id);
    Node rotated = read_node(new_root);
    rotated.left = erase_node(rotated.left, key, value);
    write_node(new_root, rotated);
    return new_root;
  }

  void find_and_print(std::uint32_t root_id, const char *key, bool &first) {
    if (root_id == 0) {
      return;
    }

    Node root = read_node(root_id);
    const int cmp = compare_key_only(key, root.key);
    if (cmp < 0) {
      find_and_print(root.left, key, first);
      return;
    }
    if (cmp > 0) {
      find_and_print(root.right, key, first);
      return;
    }

    find_and_print(root.left, key, first);
    if (!first) {
      std::cout << ' ';
    }
    std::cout << root.value;
    first = false;
    find_and_print(root.right, key, first);
  }
};

} // namespace

int main() {
  std::ios::sync_with_stdio(false);
  std::cin.tie(nullptr);

  FileTreap database;
  int n = 0;
  std::cin >> n;
  for (int i = 0; i < n; ++i) {
    std::string command;
    std::string key;
    std::cin >> command >> key;
    if (command == "insert") {
      int value = 0;
      std::cin >> value;
      database.insert(key, value);
    } else if (command == "delete") {
      int value = 0;
      std::cin >> value;
      database.erase(key, value);
    } else {
      database.find(key);
    }
  }
  return 0;
}
