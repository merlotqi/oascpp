#include <oascpp/schema/compiler.hpp>
#include <string>
#include <utility>

namespace oascpp::schema {

Result<CompiledSchema> SchemaCompiler::compile(const ParsedDocument& document, ValueView root,
                                               const CompileOptions& options) {
  SchemaCompiler compiler(document, options);
  compiler.compile_root(root);
  if (compiler.failed_) {
    return Error{compiler.error_code_, std::move(compiler.error_message_)};
  }
  return std::move(compiler.schema_);
}

SchemaCompiler::SchemaCompiler(const ParsedDocument& document, const CompileOptions& options)
    : root_document_(&document), options_(options) {
  schema_.documents_.push_back(&document);
  schema_.profile_ = profile_for(options_.dialect);
  // auto_detect has no profile of its own; the dialect is fixed once the root
  // `$schema` has been read.
  if (options_.dialect != Dialect::auto_detect && !schema_.profile_.supported) {
    fail(ErrorCode::unsupported_dialect, "this dialect is not supported yet");
  }
  schema_.vocabularies_ = default_vocabularies(options_.dialect);
}

void SchemaCompiler::compile_root(ValueView root) {
  if (failed_) {
    return;
  }
  if (!root.valid()) {
    fail(ErrorCode::schema_invalid, "schema document is empty");
    return;
  }
  active_doc_ = 0;
  resolve_dialect(root);
  if (failed_) {
    return;
  }
  build_source_locations(0, root);
  discover_resources(0, root, options_.base_uri);
  if (failed_) {
    return;
  }
  const SchemaId root_id = compile_schema(root);
  if (failed_) {
    return;
  }
  finalize_resources();
  if (failed_) {
    return;
  }
  schema_.root_ = root_id;
  schema_.entries_.push_back(root_id);
  // Sentinel so text() can always form a valid view from data() + offset.
  schema_.text_.push_back('\0');
}

void SchemaCompiler::build_source_locations(std::uint32_t doc_index, ValueView root) {
  if (source_locations_.size() <= doc_index) {
    source_locations_.resize(doc_index + 1);
  }

  struct Pending {
    ValueView view;
    std::uint32_t parent;
    std::uint32_t position;
  };

  std::vector<SourceLocation>& locations = source_locations_[doc_index];
  locations.assign(schema_.document_at(doc_index).node_count(), SourceLocation{});

  std::vector<Pending> pending;
  pending.push_back({root, no_schema, 0});
  while (!pending.empty()) {
    Pending current = std::move(pending.back());
    pending.pop_back();
    locations[current.view.index()] = {current.parent, current.position};

    if (current.view.is_object()) {
      std::uint32_t position = 0;
      for (const ValueView member : current.view) {
        pending.push_back({member, current.view.index(), position++});
      }
    } else if (current.view.is_array()) {
      for (std::size_t index = 0; index < current.view.size(); ++index) {
        pending.push_back({current.view.at(index), current.view.index(), static_cast<std::uint32_t>(index)});
      }
    }
  }
}

std::string SchemaCompiler::source_path(std::uint32_t doc_index, std::uint32_t source) const {
  if (doc_index >= source_locations_.size()) {
    return std::string();
  }
  const std::vector<SourceLocation>& locations = source_locations_[doc_index];
  const ParsedDocument& document = schema_.document_at(doc_index);

  std::vector<std::string> tokens;
  while (source < locations.size()) {
    const SourceLocation& location = locations[source];
    if (location.parent == no_schema) {
      break;
    }
    const ValueView parent(&document, location.parent);
    if (parent.is_object()) {
      tokens.emplace_back(ValueView(&document, source).key());
    } else {
      tokens.push_back(std::to_string(location.position));
    }
    source = location.parent;
  }

  std::string path;
  for (auto token = tokens.rbegin(); token != tokens.rend(); ++token) {
    path.push_back('/');
    append_escaped_pointer_token(path, *token);
  }
  return path;
}

SchemaId SchemaCompiler::compile_schema_in(std::uint32_t doc_index, ValueView view) {
  const std::uint32_t saved = active_doc_;
  active_doc_ = doc_index;
  const SchemaId id = compile_schema(view);
  active_doc_ = saved;
  return id;
}

SchemaId SchemaCompiler::compile_schema(ValueView view) {
  if (failed_) {
    return no_schema;
  }
  if (!view.valid()) {
    fail(ErrorCode::schema_invalid, "schema is missing");
    return no_schema;
  }

  const std::uint32_t source = view.index();
  const std::uint64_t key = (static_cast<std::uint64_t>(active_doc_) << 32) | source;
  const auto existing = compiled_.find(key);
  if (existing != compiled_.end()) {
    return existing->second;
  }
  if (depth_ >= options_.max_depth) {
    fail(ErrorCode::schema_invalid, "max_depth (" + std::to_string(options_.max_depth) + ") exceeded");
    return no_schema;
  }
  if (schema_.nodes_.size() >= options_.max_schemas) {
    fail(ErrorCode::schema_invalid, "max_schemas (" + std::to_string(options_.max_schemas) + ") exceeded");
    return no_schema;
  }

  // Allocate before descending so recursive references can find this node.
  const SchemaId id = static_cast<SchemaId>(schema_.nodes_.size());
  schema_.nodes_.push_back(SchemaNode{});
  compiled_.emplace(key, id);

  SchemaNode node;
  node.source = DocumentRef{active_doc_, source};
  node.resource_id = resource_for(active_doc_, source);
  if (active_doc_ < source_locations_.size() && source < source_locations_[active_doc_].size()) {
    const std::string path = source_path(active_doc_, source);
    append_text(node.schema_path_off, node.schema_path_len, path);
  }
  ++depth_;
  fill_node(node, view);
  --depth_;
  if (failed_) {
    return no_schema;
  }
  schema_.nodes_[id] = node;
  return id;
}

void SchemaCompiler::fill_node(SchemaNode& node, ValueView view) {
  if (view.is_boolean()) {
    if (!view.as_boolean()) {
      node.flags |= schema_flag_false;
    }
    return;
  }
  if (!view.is_object()) {
    fail(ErrorCode::schema_invalid, "schema must be an object or a boolean");
    return;
  }

  read_refs(node, view);
  read_type(node, view);
  read_numeric(node, view);
  read_string_keywords(node, view);
  read_array_keywords(node, view);
  read_object_keywords(node, view);
  read_composition(node, view);
  read_value_keywords(node, view);
  read_metadata(node, view);
}

Result<CompiledSchema> compile_schema(const ParsedDocument& document, ValueView root, const CompileOptions& options) {
  return SchemaCompiler::compile(document, root, options);
}

}  // namespace oascpp::schema
