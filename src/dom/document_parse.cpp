#include <optional>
#include <set>
#include "html.h"
#include "attr_key.h"
#include "document.h"
#include "document_container.h"
#include "element_animations.h"
#include "el_anchor.h"
#include "el_base.h"
#include "el_body.h"
#include "el_break.h"
#include "el_cdata.h"
#include "el_comment.h"
#include "el_control.h"
#include "el_meter.h"
#include "el_option.h"
#include "el_div.h"
#include "el_font.h"
#include "el_image.h"
#include "el_canvas.h"
#include "el_media.h"
#include "el_iframe.h"
#include "el_embed.h"
#include "el_svg.h"
#include "el_link.h"
#include "el_para.h"
#include "el_script.h"
#include "el_style.h"
#include "el_table.h"
#include "el_td.h"
#include "el_text.h"
#include "el_title.h"
#include "el_tr.h"
#include <lexbor/dom/interfaces/processing_instruction.h>
#include <lexbor/html/html.h>
#include <lexbor/html/tag.h>
#include "html_tag.h"
#include "render_item.h"
#include "stylesheet.h"
#include "types.h"
#include "document_internal.h"
#include "fragment_scan.h"

namespace yurba::html
{
	parsed_fragment document::parse_fragment(const element::ptr& parent, const std::string& html)
	{
		const char* context = "body";
		if(parent && parent->get_tagName()[0] && strcmp(parent->get_tagName(), "html") != 0)
		{
			context = parent->get_tagName();
		}

		// no namespaces kept: below <svg> is SVG unless a <foreignObject> is in between
		int ns = LXB_NS_HTML;
		for(element::ptr n = parent; n; n = n->parent())
		{
			const char* tag = n->get_tagName();
			if(!tag) break;

			if(!strcmp(tag, "svg"))
			{
				ns = LXB_NS_SVG;
				break;
			}

			if(!strcmp(tag, "math"))
			{
				ns = LXB_NS_MATH;
				break;
			}

			if(!_stricmp(tag, "foreignObject"))
			{
				ns = n == parent ? LXB_NS_SVG : LXB_NS_HTML;
				break;
			}

			if(!strcmp(tag, "body") || !strcmp(tag, "html")) break;
		}

		return parse_html_fragment(context, html.data(), html.size(), ns);
	}

	// one lexbor document per thread, reset after each fragment
	static lxb_html_document_t* fragment_document()
	{
		struct holder
		{
				lxb_html_document_t* doc = nullptr;

				~holder()
				{
					if(doc) lxb_html_document_destroy(doc);
				}
		};

		thread_local holder h;
		if(!h.doc)
		{
			h.doc = lxb_html_document_create();
		}

		return h.doc;
	}

	struct document::element_builder final : fragment_builder
	{
			document& doc;
			const document::ptr self;
			std::vector<element::ptr> nodes; // the top level
			std::vector<element*> opened;
			std::string buffer;

			explicit element_builder(document& d) : doc(d), self(d.shared_from_this()) {}

			const html_tag* open(std::string_view tag, const std::vector<fragment_attr>& attrs) override
			{
				string_map map;
				if(!attrs.empty()) map.reserve(attrs.size());
				for(const fragment_attr& attr : attrs)
					map.append(attr.name, attr.value);

				buffer = tag;
				const string_id id = _id(buffer);
				element::ptr el = make(buffer.c_str(), id, map);
				html_tag* made = el->as_html_tag();
				if(made && !map.empty())
				{
					made->m_attrs = std::move(map);
					made->m_inline_changed = made->m_attrs.contains("style");
					made->read_names(doc.m_mode);
					if(id == _input_) made->attributes_taken();
				}

				add_open(std::move(el));
				return made;
			}

			void copy(const html_tag& from) override
			{
				static const string_map none;

				const string_id id = from.tag();
				element::ptr el = make(from.get_tagName(), id, none);
				if(html_tag* made = el->as_html_tag(); made && !from.m_attrs.empty())
				{
					made->m_attrs = from.m_attrs;
					made->m_inline_changed = made->m_attrs.contains("style");
					made->m_classes = from.m_classes;
					made->m_id = from.m_id;
					made->note_class_bits();
					if(id == _input_) made->attributes_taken();
				}

				add_open(std::move(el));
			}

			void close() override { opened.pop_back(); }

			void text(std::string_view text) override
			{
				buffer = text;
				auto el = make_element<el_text>(buffer, self);
				el->use_pieces();
				add(std::move(el));
			}

			void comment(std::string_view text) override
			{
				buffer = text;
				auto el = make_element<el_comment>(self);
				el->set_data(buffer.c_str());
				add(std::move(el));
			}

		private:
			element::ptr make(const char* tag, string_id id, const string_map& attrs) const
			{
				element::ptr el = doc.m_container ? doc.m_container->create_element(tag, attrs, self) : nullptr;
				if(!el) el = doc.make_by_tag(id, self);

				el->set_tag_id(id);
				return el;
			}

			void add(element::ptr el)
			{
				if(opened.empty())
					nodes.push_back(std::move(el));
				else
					opened.back()->append_new(std::move(el));
			}

			void add_open(element::ptr el)
			{
				// in a finalized document it gets them when inserted (add_field_texts)
				if(el->tag() == _input_ && !doc.m_finalized) doc.add_field_text(el);

				element* added = el.get();
				add(std::move(el));
				opened.push_back(added);
			}
	};

	static bool same_tree(const element& a, const element& b)
	{
		if(a.tag() != b.tag() || a.id() != b.id() || a.is_text() != b.is_text() || a.is_comment() != b.is_comment()) return false;

		if(a.is_text() || a.is_comment())
		{
			std::string a_text;
			std::string b_text;
			a.get_text(a_text);
			b.get_text(b_text);
			return a_text == b_text;
		}

		auto same = [](const element::ptr& x, const element::ptr& y)
		{
			return same_tree(*x, *y);
		};

		const string_map& a_attrs = a.attributes();
		const string_map& b_attrs = b.attributes();
		return std::equal(a_attrs.begin(), a_attrs.end(), b_attrs.begin(), b_attrs.end()) &&
		       std::equal(a.children().begin(), a.children().end(), b.children().begin(), b.children().end(), same);
	}

	// for YURBA_HTML_FRAGMENT_CHECK; fast: null if the markup is not simple
	static void check_fragment(const parsed_fragment* fast, const parsed_fragment& full, const char* context, std::string_view html)
	{
		static FILE* f = fopen(getenv("YURBA_HTML_FRAGMENT_CHECK"), "a");
		if(!f) return;

		auto same = [](const element::ptr& x, const element::ptr& y)
		{
			return same_tree(*x, *y);
		};

		const bool equal = fast && std::ranges::equal(fast->nodes, full.nodes, same);
		std::string shown(html.substr(0, !fast || equal ? 200 : 4000));
		std::replace(shown.begin(), shown.end(), '\n', ' ');

		fprintf(f, "%s %s %zu: %s\n", !fast ? "full" : equal ? "fast" : "DIFF", context, html.size(), shown.c_str());
		fflush(f);
	}

	parsed_fragment document::parse_html_fragment(const char* context, const char* html, size_t size, int ns)
	{
		static const bool check = getenv("YURBA_HTML_FRAGMENT_CHECK") != nullptr;
		std::optional<parsed_fragment> fast;

		if(!ns || ns == LXB_NS_HTML)
		{
			element_builder built(*this);
			if(scan_fragment(context, {html, size}, built))
			{
				fast = parsed_fragment{std::move(built.nodes), built.names, built.sources};
				if(!check) return std::move(*fast);
			}
		}

		parsed_fragment full;
		lxb_html_document_t* fragment = fragment_document();
		if(!fragment) return full;

		lxb_html_document_scripting_set(fragment, true);
		fragment->dom_document.compat_mode = m_mode == quirks_mode           ? LXB_DOM_DOCUMENT_CMODE_QUIRKS
		                                     : m_mode == limited_quirks_mode ? LXB_DOM_DOCUMENT_CMODE_LIMITED_QUIRKS
		                                                                     : LXB_DOM_DOCUMENT_CMODE_NO_QUIRKS;

		lxb_dom_element_t* ctx = lxb_dom_document_create_element(&fragment->dom_document, reinterpret_cast<const lxb_char_t*>(context),
		                                                         strlen(context), nullptr);
		if(ctx && ns && ns != LXB_NS_HTML)
		{
			lxb_dom_interface_node(ctx)->ns = (lxb_ns_id_t) ns;
		}

		if(ctx)
		{
			lxb_dom_node_t* root = lxb_html_document_parse_fragment(fragment, ctx, reinterpret_cast<const lxb_char_t*>(html), size);
			elements_list elements;
			if(root) create_node(root, elements, true, false);
			full.nodes.assign(elements.begin(), elements.end());
		}

		lxb_html_document_clean(fragment);

		if(check) check_fragment(fast ? &*fast : nullptr, full, context, {html, size});
		return fast ? std::move(*fast) : std::move(full);
	}

	encoding adjust_meta_encoding(encoding meta_encoding, encoding current_encoding)
	{
		if(current_encoding == encoding::utf_16le || current_encoding == encoding::utf_16be)
		{
			return current_encoding;
		}

		if(meta_encoding == encoding::utf_16le || meta_encoding == encoding::utf_16be)
		{
			return encoding::utf_8;
		}

		if(meta_encoding == encoding::x_user_defined)
		{
			return encoding::windows_1252;
		}

		return meta_encoding;
	}

	// a <template>'s children are those of its content
	namespace lxb
	{
		static bool is_element(const lxb_dom_node_t* node)
		{
			return node->type == LXB_DOM_NODE_TYPE_ELEMENT;
		}

		static bool is_html(const lxb_dom_node_t* node, lxb_tag_id_t tag)
		{
			return node->type == LXB_DOM_NODE_TYPE_ELEMENT && node->local_name == tag && node->ns == LXB_NS_HTML;
		}

		static lxb_dom_node_t* first_child(lxb_dom_node_t* node)
		{
			if(is_html(node, LXB_TAG_TEMPLATE))
			{
				lxb_dom_document_fragment_t* content = lxb_html_interface_template(node)->content;
				return content ? content->node.first_child : nullptr;
			}

			return node->first_child;
		}

		static bool has_element_children(lxb_dom_node_t* node)
		{
			for(lxb_dom_node_t* child = first_child(node); child; child = child->next)
			{
				if(is_element(child)) return true;
			}

			return false;
		}

		// lower case, SVG elements in camel case
		static std::string tag_name(lxb_dom_node_t* node)
		{
			if(node->ns == LXB_NS_SVG)
			{
				const lxb_html_tag_fixname_t* fixed = lxb_html_tag_fixname_svg(node->local_name);
				if(fixed && fixed->name) return std::string(reinterpret_cast<const char*>(fixed->name), fixed->len);
			}

			size_t len = 0;
			const lxb_char_t* name = lxb_dom_element_qualified_name(lxb_dom_interface_element(node), &len);
			return name ? std::string(reinterpret_cast<const char*>(name), len) : std::string();
		}

		// with its prefix: xlink:href
		static std::string attr_name(lxb_dom_attr_t* attr)
		{
			size_t len = 0;
			const lxb_char_t* name = lxb_dom_attr_qualified_name(attr, &len);
			return name ? std::string(reinterpret_cast<const char*>(name), len) : std::string();
		}

		// what html_tag stores it under
		static std::string key_of(lxb_dom_attr_t* attr)
		{
			switch(attr->node.ns)
			{
			case LXB_NS_XLINK:
				return attr_key::make(attr_key::k_xlink_uri, attr_name(attr));

			case LXB_NS_XML:
				return attr_key::make(attr_key::k_xml_uri, attr_name(attr));

			case LXB_NS_XMLNS:
				return attr_key::make(attr_key::k_xmlns_uri, attr_name(attr));

			default:
				return attr_name(attr);
			}
		}

		static std::string attr_value(lxb_dom_attr_t* attr)
		{
			size_t len = 0;
			const lxb_char_t* value = lxb_dom_attr_value(attr, &len);
			return value ? std::string(reinterpret_cast<const char*>(value), len) : std::string();
		}

		static lxb_dom_attr_t* find_attr(lxb_dom_node_t* node, const char* name)
		{
			return lxb_dom_element_attr_by_name(lxb_dom_interface_element(node), reinterpret_cast<const lxb_char_t*>(name), strlen(name));
		}

		static std::string text(lxb_dom_node_t* node)
		{
			const lexbor_str_t& str = lxb_dom_interface_character_data(node)->data;
			return std::string(reinterpret_cast<const char*>(str.data), str.length);
		}
	} // namespace lxb

	encoding get_meta_encoding(lxb_dom_node_t* root)
	{
		lxb_dom_node_t* head = nullptr;
		for(lxb_dom_node_t* node = root->first_child; node; node = node->next)
		{
			if(lxb::is_html(node, LXB_TAG_HEAD))
			{
				head = node;
				break;
			}
		}

		if(!head)
		{
			return encoding::null;
		}

		for(lxb_dom_node_t* node = head->first_child; node; node = node->next)
		{
			if(!lxb::is_html(node, LXB_TAG_META))
			{
				continue;
			}

			lxb_dom_attr_t* charset_attr = lxb::find_attr(node, "charset");
			lxb_dom_attr_t* http_equiv_attr = lxb::find_attr(node, "http-equiv");
			lxb_dom_attr_t* content_attr = lxb::find_attr(node, "content");

			std::string charset = charset_attr ? lxb::attr_value(charset_attr) : std::string();
			std::string http_equiv = http_equiv_attr ? lxb::attr_value(http_equiv_attr) : std::string();
			std::string content = content_attr ? lxb::attr_value(content_attr) : std::string();

			if(charset_attr)
			{
				auto encoding = get_encoding(charset);
				if(encoding != encoding::null)
				{
					return encoding;
				}
			}
			else if(http_equiv_attr && t_strcasecmp(http_equiv.c_str(), "content-type") == 0 && content_attr)
			{
				auto encoding = extract_encoding_from_meta_element(content);
				if(encoding != encoding::null)
				{
					return encoding;
				}
			}
		}

		return encoding::null;
	}

	static lxb_html_document_t* parse_utf8(const std::string& text)
	{
		lxb_html_document_t* parsed = lxb_html_document_create();
		lxb_html_document_scripting_set(parsed, true);

		// text may hold NULs
		lxb_html_document_parse(parsed, reinterpret_cast<const lxb_char_t*>(text.data()), text.size());
		return parsed;
	}

	lxb_html_document_t* document::parse_html(estring str)
	{
		encoding_sniffing_algorithm(str);
		m_encoding = str.encoding;

		if(str.encoding == encoding::utf_8)
		{
			m_text = str;
			if(m_text.starts_with("\xEF\xBB\xBF")) m_text.erase(0, 3);
		}
		else
		{
			decode(str, str.encoding, m_text);
		}

		if(str.xml) m_text = xml_to_html(m_text);

		// freed after create_node, so it goes to the scratch heap
		lxb_html_document_t* parsed;
		{
			scratch_scope scratch;
			parsed = parse_utf8(m_text);
		}

		if(str.confidence == confidence::certain)
		{
			return parsed;
		}

		lxb_dom_element_t* html = lxb_dom_document_element(&parsed->dom_document);
		encoding meta_encoding = html ? get_meta_encoding(lxb_dom_interface_node(html)) : encoding::null;
		if(meta_encoding != encoding::null)
		{
			encoding new_encoding = adjust_meta_encoding(meta_encoding, str.encoding);
			if(new_encoding != str.encoding)
			{
				lxb_html_document_destroy(parsed);
				m_text.clear();
				m_encoding = new_encoding;

				if(new_encoding == encoding::utf_8)
				{
					m_text = str;
				}
				else
				{
					decode(str, new_encoding, m_text);
				}

				if(str.xml) m_text = xml_to_html(m_text);

				scratch_scope scratch;
				parsed = parse_utf8(m_text);
			}
		}

		return parsed;
	}

	// data-cfemail: hex bytes, the first XORs the rest
	static std::string decode_cf_email(const std::string& hex)
	{
		std::string ret;
		if(hex.size() < 4 || hex.size() % 2) return ret;

		auto byte = [&](size_t i)
		{
			return static_cast<int>(std::strtol(hex.substr(i, 2).c_str(), nullptr, 16));
		};

		int key = byte(0);
		for(size_t i = 2; i + 1 < hex.size(); i += 2)
		{
			ret += static_cast<char>(byte(i) ^ key);
		}

		return ret.contains('@') ? ret : std::string();
	}

	static void escape_xml(const char* str, std::string& out, bool attribute)
	{
		for(; *str; str++)
		{
			switch(*str)
			{
			case '&':
				out += "&amp;";
				break;

			case '<':
				out += "&lt;";
				break;

			case '>':
				out += "&gt;";
				break;

			case '"':
				if(attribute)
				{
					out += "&quot;";
					break;
				}

				[[fallthrough]];
			default:
				out += *str;
			}
		}
	}

	static void serialize_svg_attributes(lxb_dom_node_t* node, std::string& out, bool root)
	{
		static const char* root_skip[] = {"width",
		                                  "height",
		                                  "style",
		                                  "color",
		                                  "fill",
		                                  "fill-opacity",
		                                  "fill-rule",
		                                  "stroke",
		                                  "stroke-width",
		                                  "stroke-opacity",
		                                  "stroke-linecap",
		                                  "stroke-linejoin",
		                                  "stroke-miterlimit",
		                                  "stroke-dasharray",
		                                  "stroke-dashoffset"};

		for(lxb_dom_attr_t* attr = lxb_dom_element_first_attribute(lxb_dom_interface_element(node)); attr;
		    attr = lxb_dom_element_next_attribute(attr))
		{
			std::string name = lxb::attr_name(attr);
			if(root && std::any_of(std::begin(root_skip), std::end(root_skip),
			                       [&](const char* skip) { return t_strcasecmp(skip, name.c_str()) == 0; }))
			{
				continue;
			}

			out += ' ';
			out += name;
			out += "=\"";
			escape_xml(lxb::attr_value(attr).c_str(), out, true);
			out += '"';
		}
	}

	// ids are registered so other inline SVGs can reference them
	static void serialize_svg(void* gnode, std::string& out, std::set<std::string>& ids, document* doc, int depth = 0)
	{
		if(depth > 512) return;

		auto* node = static_cast<lxb_dom_node_t*>(gnode);
		switch(node->type)
		{
		case LXB_DOM_NODE_TYPE_ELEMENT:
		{
			std::string name = lxb::tag_name(node);
			if(name.empty())
			{
				break;
			}

			size_t start = out.size();
			out += '<';
			out += name;
			serialize_svg_attributes(node, out, false);

			if(!lxb::first_child(node))
			{
				out += "/>";
			}
			else
			{
				out += '>';
				for(lxb_dom_node_t* child = lxb::first_child(node); child; child = child->next)
				{
					serialize_svg(child, out, ids, doc, depth + 1);
				}

				out += "</" + name + ">";
			}

			if(lxb_dom_attr_t* id = lxb::find_attr(node, "id"))
			{
				std::string value = lxb::attr_value(id);
				ids.insert(value);
				doc->add_svg_definition(value, start, out.size() - start);
			}
		}
		break;

		case LXB_DOM_NODE_TYPE_TEXT:
		case LXB_DOM_NODE_TYPE_CDATA_SECTION:
			escape_xml(lxb::text(node).c_str(), out, false);
			break;

		default:
			break;
		}
	}

	// deeper elements are flattened
	static constexpr int max_parse_depth = 512;

	// in document order; Cloudflare's hidden e-mail addresses are decoded as its script does
	static string_map read_attributes(lxb_dom_node_t* node, std::string& cf_email)
	{
		string_map attrs;
		for(lxb_dom_attr_t* attr = lxb_dom_element_first_attribute(lxb_dom_interface_element(node)); attr;
		    attr = lxb_dom_element_next_attribute(attr))
		{
			size_t name_size = 0;
			size_t value_size = 0;
			const lxb_char_t* name = lxb_dom_attr_qualified_name(attr, &name_size);
			const lxb_char_t* text = lxb_dom_attr_value(attr, &value_size);

			std::string key;
			std::string_view key_text(reinterpret_cast<const char*>(name), name ? name_size : 0);
			if(attr->node.ns == LXB_NS_XLINK || attr->node.ns == LXB_NS_XML || attr->node.ns == LXB_NS_XMLNS)
			{
				key = lxb::key_of(attr);
				key_text = key;
			}

			if(!attrs.contains(key_text)) attrs.set(key_text, {reinterpret_cast<const char*>(text), text ? value_size : 0});
		}

		auto it = attrs.find("data-cfemail");
		if(it != attrs.end()) cf_email = decode_cf_email(it->second);

		auto href = attrs.find("href");
		if(href != attrs.end() && href->second.contains("/cdn-cgi/l/email-protection#"))
		{
			std::string email = decode_cf_email(href->second.substr(href->second.find('#') + 1));
			if(!email.empty()) attrs.set("href", "mailto:" + email);
		}

		return attrs;
	}

	// too deep: flatten iteratively so the stack can't overflow
	void document::create_flat(void* gnode, elements_list& elements, bool parseTextNode)
	{
		if(m_parse_flat) return;

		auto* node = static_cast<lxb_dom_node_t*>(gnode);
		m_parse_flat = true;
		std::vector<lxb_dom_node_t*> stack = {lxb::first_child(node)};
		while(!stack.empty())
		{
			lxb_dom_node_t* child = stack.back();
			if(!child)
			{
				stack.pop_back();
				continue;
			}

			stack.back() = child->next;

			// create_node adds text-only children itself
			create_node(child, elements, parseTextNode, true);

			if(lxb::is_element(child) && lxb::has_element_children(child))
			{
				stack.push_back(lxb::first_child(child));
			}
		}

		m_parse_flat = false;
	}

	void document::create_svg(void* gnode, const element::ptr& ret, el_svg& svg)
	{
		auto* node = static_cast<lxb_dom_node_t*>(gnode);
		std::string root_attrs;
		std::string content;
		std::set<std::string> ids;
		serialize_svg_attributes(node, root_attrs, true);

		for(lxb_dom_node_t* child = lxb::first_child(node); child; child = child->next)
		{
			serialize_svg(child, content, ids, this);
		}

		commit_svg_definitions(content);
		svg.set_source(std::move(root_attrs), std::move(content), std::move(ids));

		// kept for scripts but not laid out
		elements_list child;
		m_parse_depth++;
		for(lxb_dom_node_t* c = lxb::first_child(node); c; c = c->next)
		{
			child.clear();
			create_node(c, child, true, true);
			std::for_each(child.begin(), child.end(), [&ret](element::ptr& el) { ret->appendChild(el); });
		}

		m_parse_depth--;
	}

	void document::create_element_node(void* gnode, elements_list& elements, bool parseTextNode)
	{
		auto* node = static_cast<lxb_dom_node_t*>(gnode);
		std::string cf_email;
		string_map attrs = read_attributes(node, cf_email);

		element::ptr ret;
		const std::string tag_name = lxb::tag_name(node);
		const char* tag = tag_name.c_str();

		if(tag[0])
		{
			ret = create_element(tag, attrs);
		}

		if(lxb::is_html(node, LXB_TAG_SCRIPT))
		{
			parseTextNode = false;
		}

		bool has_element_children = lxb::has_element_children(node);
		if(ret && has_element_children && m_parse_depth >= max_parse_depth)
		{
			elements.push_back(ret);
			create_flat(node, elements, parseTextNode);
		}
		else if(auto svg = ret && ret->tag() == _svg_ ? std::dynamic_pointer_cast<el_svg>(ret) : nullptr)
		{
			create_svg(node, ret, *svg);
			elements.push_back(ret);
		}
		else if(ret && !cf_email.empty())
		{
			add_text_children(ret, cf_email);
			elements.push_back(ret);
		}
		else if(ret)
		{
			elements_list child;
			m_parse_depth++;
			for(lxb_dom_node_t* c = lxb::first_child(node); c; c = c->next)
			{
				if(c->type == LXB_DOM_NODE_TYPE_TEXT)
				{
					ret->appendChild(create_text_node(c, parseTextNode));
					continue;
				}

				child.clear();
				create_node(c, child, parseTextNode, true);
				std::for_each(child.begin(), child.end(), [&ret](element::ptr& el) { ret->appendChild(el); });
			}

			m_parse_depth--;

			const string_id id = ret->tag();
			if(id == _textarea_ || (!m_finalized && (id == _input_ || id == _select_)))
			{
				// in a finalized document the others get theirs when inserted (add_field_texts)
				add_field_text(ret);
			}
			else if(auto meter = id == _progress_ || id == _meter_ ? dynamic_cast<el_meter*>(ret.get()) : nullptr)
			{
				meter->ensure_parts();
			}

			elements.push_back(ret);
		}
	}

	element::ptr document::create_text_node(void* gnode, bool parseTextNode)
	{
		const std::string text = lxb::text(static_cast<lxb_dom_node_t*>(gnode));
		auto el = make_element<el_text>(text, shared_from_this());
		if(parseTextNode || text.find_first_not_of(" \t\n\f\r") == std::string::npos) el->use_pieces();

		return el;
	}

	void document::create_node(void* gnode, elements_list& elements, bool parseTextNode, bool process_root)
	{
		auto* node = static_cast<lxb_dom_node_t*>(gnode);
		switch(node->type)
		{
		case LXB_DOM_NODE_TYPE_ELEMENT:
		{
			if(process_root)
			{
				create_element_node(node, elements, parseTextNode);
			}
			else
			{
				for(lxb_dom_node_t* c = lxb::first_child(node); c; c = c->next)
				{
					create_node(c, elements, parseTextNode, true);
				}
			}
		}
		break;

		case LXB_DOM_NODE_TYPE_TEXT:
		{
			elements.push_back(create_text_node(node, parseTextNode));
		}
		break;

		case LXB_DOM_NODE_TYPE_CDATA_SECTION:
		{
			element::ptr ret = std::make_shared<el_cdata>(shared_from_this());
			ret->set_data(lxb::text(node).c_str());
			elements.push_back(ret);
		}
		break;

		case LXB_DOM_NODE_TYPE_COMMENT:
		{
			element::ptr ret = make_element<el_comment>(shared_from_this());
			ret->set_data(lxb::text(node).c_str());
			elements.push_back(ret);
		}
		break;

		case LXB_DOM_NODE_TYPE_PROCESSING_INSTRUCTION:
		{
			// processing instructions become comments, as in the HTML parser
			auto* pi = lxb_dom_interface_processing_instruction(node);
			element::ptr ret = make_element<el_comment>(shared_from_this());
			std::string data = "?" + std::string(reinterpret_cast<const char*>(pi->target.data), pi->target.length);

			std::string text = lxb::text(node);
			if(!text.empty()) data += " " + text;

			ret->set_data((data + "?").c_str());
			elements.push_back(ret);
		}
		break;

		default:
			break;
		}
	}

	// the element of this kind, without a name yet
	element::ptr document::make_by_tag(string_id tag_id, const document::ptr& self)
	{
		element::ptr ret;
		switch(tag_id)
		{
		case _br_:
			ret = make_element<el_break>(self);
			break;

		case _p_:
			ret = make_element<el_para>(self);
			break;

		case _img_:
			ret = make_element<el_image>(self);
			break;

		case _canvas_:
			ret = make_element<el_canvas>(self);
			break;

		case _video_:
		case _audio_:
			ret = make_element<el_media>(self);
			break;

		case _iframe_:
			ret = make_element<el_iframe>(self);
			m_frame_elements.push_back(ret);
			break;

		case _embed_:
		case _object_:
			ret = make_element<el_embed>(self);
			m_frame_elements.push_back(ret);
			break;

		case _input_:
		case _textarea_:
		case _select_:
			ret = make_element<el_control>(self);
			break;

		case _progress_:
		case _meter_:
			ret = make_element<el_meter>(self);
			break;

		case _option_:
			ret = make_element<el_option>(self);
			break;

		case _svg_:
			ret = make_element<el_svg>(self);
			break;

		case _table_:
			ret = make_element<el_table>(self);
			break;

		case _td_:
		case _th_:
		case _col_:
		case _colgroup_:
			ret = make_element<el_td>(self); // also maps a column's width attribute
			break;

		case _link_:
			ret = make_element<el_link>(self);
			break;

		case _title_:
			ret = make_element<el_title>(self);
			break;

		case _a_:
			ret = make_element<el_anchor>(self);
			break;

		case _tr_:
			ret = make_element<el_tr>(self);
			break;

		case _style_:
			ret = make_element<el_style>(self);
			break;

		case _base_:
			ret = make_element<el_base>(self);
			break;

		case _body_:
			ret = make_element<el_body>(self);
			break;

		case _div_:
			ret = make_element<el_div>(self);
			break;

		case _script_:
			ret = make_element<el_script>(self);
			break;

		case _font_:
			ret = make_element<el_font>(self);
			break;

		default:
			ret = make_element<html_tag>(self);
			break;
		}
		return ret;
	}

	element::ptr document::copy_element(const html_tag& from)
	{
		const document::ptr self = shared_from_this();
		static const string_map none;

		element::ptr ret = m_container ? m_container->create_element(from.get_tagName(), none, self) : nullptr;
		if(!ret) ret = make_by_tag(from.tag(), self);

		ret->set_tag_id(from.tag());
		if(auto tag = ret->as_html_tag()) tag->copy_attributes(from);
		return ret;
	}

	element::ptr document::create_element(const char* tag_name, const string_map& attributes)
	{
		element::ptr newTag;
		document::ptr this_doc = shared_from_this();

		// the name's id, looked up once: the kind below and the element's tag (set_tagName lowercases a copy first)
		const string_id tag_id = _id(tag_name);
		bool lower = true;
		for(const char* p = tag_name; *p; p++)
		{
			if(*p >= 'A' && *p <= 'Z')
			{
				lower = false;
				break;
			}
		}

		if(m_container)
		{
			newTag = m_container->create_element(tag_name, attributes, this_doc);
		}

		if(!newTag)
		{
			// one lookup instead of a strcmp per kind; tag_name as given (an upper-case name stays a plain html_tag,
			// as the comparisons had it)
			newTag = make_by_tag(tag_id, this_doc);
		}

		if(newTag)
		{
			if(lower)
				newTag->set_tag_id(tag_id);
			else
				newTag->set_tagName(tag_name);

			// these follow each attribute, and set_attr puts names in lower case
			auto has_capitals = [](const string_map::value_type& attribute)
			{
				return std::ranges::any_of(attribute.first, [](char c) { return c >= 'A' && c <= 'Z'; });
			};

			html_tag* tag = newTag->as_html_tag();
			const bool follows = tag_id == _textarea_ || tag_id == _select_ || tag_id == _option_;
			const bool as_they_are = tag && !follows && std::none_of(attributes.begin(), attributes.end(), has_capitals);

			if(as_they_are && !attributes.empty())
			{
				tag->m_attrs = attributes;
				tag->m_inline_changed = attributes.contains("style");
				tag->read_names();

				// a field's value and state come from all of them together
				if(tag_id == _input_) tag->attributes_taken();
				return newTag;
			}

			for(const auto& attribute : attributes)
			{
				newTag->set_attr(attribute.first.c_str(), attribute.second.c_str());
			}
		}

		return newTag;
	}

	void document::append_children_from_string(element& parent, const char* str, bool replace_existing)
	{
		// parent must belong to this document.
		if(parent.get_document().get() != this)
		{
			return;
		}

		// parsed as <body> content
		const parsed_fragment parsed = parse_html_fragment("body", str, strlen(str));

		auto parent_render = parent.get_render_item();

		if(replace_existing)
		{
			parent.clearRecursive();
			if(parent_render) parent_render->children().clear();
		}

		for(const auto& child : parsed.nodes)
		{
			parent.appendChild(child);

			child->parse_attributes();
			if(auto tag = dynamic_cast<html_tag*>(child.get())) tag->save_presentational_hints();
			add_field_texts(this, child);

			child->apply_stylesheet(m_master_css);
			if(auto tag = dynamic_cast<html_tag*>(child.get())) tag->apply_presentational_hints();

			child->apply_stylesheet(m_styles);

			child->apply_stylesheet(m_user_css);

			child->compute_styles();

			if(parent_render && !child->unslotted())
			{
				auto child_render = child->create_render_item(parent_render);
				if(child_render)
				{
					child_render = child_render->init();
					parent_render->add_child(child_render);
				}
			}
		}

		fix_tables_layout();
	}

	void document::dump(dumper& cout)
	{
		if(m_root_render)
		{
			m_root_render->dump(cout);
		}
	}
} // namespace yurba::html
