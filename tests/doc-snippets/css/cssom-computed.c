#include <ghoti.io/markup/css.h>
#include <ghoti.io/markup/html.h>
#include <stdio.h>
#include <string.h>

/* The layout of this page is a table of one entry: the used width of the element is 49.5px. A real consumer answers for the box it laid out. */
static GMARK_CSS_Status used_width(void * user, const void * element, const GMARK_CSS_Selector_List * pseudo, GMARK_CSS_Property_Id property, bool * applies,
    GMARK_CSS_Value_Set ** out) {
  (void)element;
  (void)pseudo;
  GMARK_CSS_Property_Value value;
  memset(&value, 0, sizeof value);
  *applies = false;
  GMARK_CSS_Property_Info info;
  GMARK_CSS_Registry * registry = (GMARK_CSS_Registry *)user;
  if (!gmark_css_registry_property_info(registry, property, &info) || strcmp(info.name, "width") != 0) {
    return GMARK_CSS_OK;   /* does not apply: the resolved value is the computed value */
  }
  if (gmark_css_parse_property_text(registry, "width", 5, "49.5px", 6, NULL, &value) != GMARK_CSS_OK || !value.set) {
    return GMARK_CSS_E_INTERNAL;
  }
  *out = value.set;   /* the document takes the set */
  *applies = true;
  return GMARK_CSS_OK;
}

static void show(GMARK_CSSOM_Decl * style, const char * property) {
  char * value = NULL;
  size_t length = 0;
  gmark_cssom_decl_get_property_value(style, property, strlen(property), &value, &length);
  GMARK_CSSOM_Origin origin = GMARK_CSSOM_ORIGIN_COMPUTED;
  bool found = false;
  gmark_cssom_computed_origin(style, property, strlen(property), &origin, &found);
  printf("%s: %s (%s)\n", property, value, origin == GMARK_CSSOM_ORIGIN_USED ? "used" : origin == GMARK_CSSOM_ORIGIN_ABSENT_LAYOUT ? "no layout" : "computed");
  gmark_cssom_buffer_free(gmark_cssom_document_allocator(gmark_cssom_decl_document(style)), value);
}

/* getComputedStyle(): a live, read-only declaration of resolved values. A color is its used value (a keyword is its sRGB color, `currentcolor` the element's color), a size is
   the used value when the layout gives one and the computed value when it does not, and the declaration reads again when the document or the tree moved. */
static void cssom_computed(void) {
  const char * html = "<!DOCTYPE html><html><head><style>p { color: red; width: 50px; border-top-style: solid } .b { color: blue }</style></head><body><p id=\"a\">x</p></body></html>";
  GMARK_Tree_Document * markup = NULL;
  GMARK_HTML_Result result;
  memset(&result, 0, sizeof result);
  gmark_html_parse(html, strlen(html), NULL, &markup, &result);
  gmark_html_result_free(&result);
  GMARK_CSS_Markup_Adapter * adapter = NULL;
  gmark_css_markup_adapter_new(markup, NULL, &adapter);
  GMARK_CSS_Selector_Match_Options match = gmark_css_markup_match_options(adapter);

  GMARK_CSS_Registry * registry = NULL;
  gmark_css_registry_new(NULL, &registry);
  GMARK_CSSOM_Layout_Interface layout;
  memset(&layout, 0, sizeof layout);
  layout.size = sizeof layout;
  layout.user = registry;
  layout.used_value = used_width;
  GMARK_CSSOM_Config config = gmark_cssom_config_default();
  config.registry = registry;
  config.element_interface = gmark_css_markup_interface(adapter);
  config.match_options = &match;
  config.tree_version = gmark_cssom_markup_tree_version;
  config.tree_version_user = markup;
  config.layout = &layout;
  GMARK_CSSOM_Document * document = NULL;
  gmark_cssom_document_new(&config, &document);
  GMARK_CSSOM_Markup_Binding * binding = NULL;
  gmark_cssom_markup_binding_new(document, gmark_cssom_document_scope(document), markup, NULL, &binding);
  gmark_cssom_markup_sync(binding, NULL);

  GMARK_Tree_Node * root = gmark_tree_document_root(markup);
  GMARK_Tree_Node * p = gmark_tree_node_next_in_order(root, root, false);
  while (p && !gmark_tree_element_is(p, GMARK_TREE_NS_HTML, "p")) {
    p = gmark_tree_node_next_in_order(root, p, false);
  }
  GMARK_CSSOM_Decl * style = NULL;
  gmark_cssom_computed_style(document, gmark_css_markup_handle(p), NULL, 0, &style);
  show(style, "color");
  show(style, "border-top-color");
  show(style, "width");
  show(style, "margin-top");

  /* the same object, after the tree changed */
  gmark_tree_element_set_attribute(p, NULL, NULL, "class", "b", 1);
  show(style, "color");

  char * text = NULL;
  size_t length = 0;
  gmark_cssom_decl_css_text(style, &text, &length);
  printf("cssText: \"%s\"\n", text);
  gmark_cssom_buffer_free(gmark_cssom_document_allocator(document), text);
  GMARK_CSSOM_Outcome outcome;
  printf("setProperty: %s\n", gmark_cssom_exception_name(gmark_cssom_decl_set_property(style, "color", 5, "green", 5, "", 0, &outcome)));

  gmark_cssom_decl_release(style);
  gmark_cssom_markup_binding_free(binding);
  gmark_cssom_document_release(document);
  gmark_css_registry_free(registry);
  gmark_css_markup_adapter_free(adapter);
  gmark_tree_document_free(markup);
}
