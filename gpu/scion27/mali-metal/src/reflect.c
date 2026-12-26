/* SPDX-License-Identifier: MIT */
/*
 * MTLFunction's arguments and returnType for a visible, stitchable function: CoreImage reads its kernels' parameters there.
 * They come from the module's "air.stitching_info", which has the types as the source wrote them, structs with their names.
 * mmtest/reflect.m checks the answer against Metal's own.
 */
#include <stdio.h>
#include <string.h>

#include "air_module.h"
#include "mm_private.h"
#include "mmd_abi.h"
#include "util/ralloc.h"

/* MTLDataType, MTLArgumentType */
enum {
   DT_NONE = 0, DT_STRUCT = 1, DT_FLOAT = 3, DT_TEXTURE = 58, DT_SAMPLER = 59, DT_POINTER = 60, DT_VOID = 61,
   ARG_TEXTURE = 2, ARG_SAMPLER = 3, ARG_IMAGEBLOCK = 17, ARG_VALUE = 18, ARG_REFERENCE = 28, ARG_STRUCT = 29,
};

struct out {
   char *text;
   size_t size, length;
   const char *why; /* the metadata this reader does not know: no reflection rather than a wrong one */
};

/* One line of mm_function_reflection */
static void
line(struct out *o, unsigned depth, unsigned kind, unsigned access, unsigned type, uint64_t offset, const char *name,
     const char *type_name)
{
   const size_t left = o->length < o->size ? o->size - o->length : 0;
   const int n = snprintf(left ? o->text + o->length : NULL, left, "%u %u %u %u %llu\t%s\t%s\n", depth, kind, access,
                          type, (unsigned long long)offset, name ? name : "", type_name ? type_name : "");
   if (n > 0)
      o->length += n;
}

static const char *
md_text(const struct air_md *n, unsigned i)
{
   return n && n->kind == AIR_MD_NODE && i < n->num_ops && n->ops[i] ? air_md_string(n->ops[i]) : NULL;
}

static const struct air_md *
md_node(const struct air_md *n, unsigned i)
{
   return n && n->kind == AIR_MD_NODE && i < n->num_ops && n->ops[i] && n->ops[i]->kind == AIR_MD_NODE ? n->ops[i] : NULL;
}

static bool
md_uint(const struct air_md *n, unsigned i, uint64_t *v)
{
   return n && n->kind == AIR_MD_NODE && i < n->num_ops && n->ops[i] && n->ops[i]->kind == AIR_MD_VALUE &&
          air_const_uint(n->ops[i]->value, v);
}

/* A type node, {"air.K_type", size, align, name, ...}: its MTLDataType, DT_NONE for one not known here. */
static unsigned
data_type(const struct air_md *t)
{
   static const struct {
      const char *name;
      unsigned type;
   } scalars[] = {
      {"air.float_type", 3}, {"air.half_type", 16}, {"air.int_type", 29}, {"air.uint_type", 33}, {"air.short_type", 37},
      {"air.ushort_type", 41}, {"air.char_type", 45}, {"air.uchar_type", 49}, {"air.bool_type", 53},
   };
   const char *k = md_text(t, 0);
   if (!k)
      return DT_NONE;
   for (unsigned i = 0; i < sizeof(scalars) / sizeof(scalars[0]); i++)
      if (!strcmp(k, scalars[i].name))
         return scalars[i].type;
   if (!strcmp(k, "air.vector_type")) {
      uint64_t n;
      const unsigned e = data_type(md_node(t, 4));
      return e >= 3 && e <= 53 && md_uint(t, 5, &n) && n >= 2 && n <= 4 ? e + (unsigned)n - 1 : DT_NONE;
   }
   if (!strcmp(k, "air.matrix_type")) { /* columns, rows: float2x2 is 7, half2x2 23 */
      uint64_t c, r;
      const unsigned e = data_type(md_node(t, 4));
      return (e == 3 || e == 16) && md_uint(t, 5, &c) && md_uint(t, 6, &r) && c >= 2 && c <= 4 && r >= 2 && r <= 4
                ? e + 4 + (e == 16 ? 3 : 0) + 3 * ((unsigned)c - 2) + (unsigned)r - 2 : DT_NONE;
   }
   if (!strncmp(k, "air.texture", 11) || !strncmp(k, "air.depth", 9))
      return DT_TEXTURE;
   if (!strcmp(k, "air.sampler_type"))
      return DT_SAMPLER;
   if (!strcmp(k, "air.lvalue_reference_type") || !strcmp(k, "air.pointer_type"))
      return DT_POINTER;
   return !strcmp(k, "air.struct_type") ? DT_STRUCT : DT_NONE;
}

/* A line for the type T called NAME, and one for each member where it is a struct. In an imageblock the members are
 * places in the tile, not values: Metal says pointers. */
static void
type_lines(struct out *o, const struct air_md *t, unsigned depth, unsigned kind, unsigned access, uint64_t offset,
           const char *name, bool block)
{
   const unsigned type = data_type(t);
   if (type == DT_NONE || depth > 8) {
      const char *k = md_text(t, 0);
      o->why = depth > 8 ? "a struct too deep" : k ? k : "a type without a name";
      return;
   }
   line(o, depth, kind, access, block && depth ? DT_POINTER : type, offset, name,
        type == DT_STRUCT ? md_text(t, 4) : NULL);
   if (type != DT_STRUCT || (block && depth))
      return;
   const struct air_md *members = md_node(t, 5);
   for (unsigned i = 0; members && i < members->num_ops && !o->why; i++) {
      const struct air_md *m = md_node(members, i); /* {"air.record_field", offset, size, type, name, attributes} */
      uint64_t at;
      if (!md_text(m, 0) || strcmp(md_text(m, 0), "air.record_field") || !md_uint(m, 1, &at)) {
         o->why = "a struct's member";
         return;
      }
      type_lines(o, md_node(m, 3), depth + 1, 0, 0, at, md_text(m, 4), block);
   }
}

static void
visible_lines(struct out *o, const struct air_module *m)
{
   const struct air_md *info = NULL;
   for (unsigned i = 0; i < m->num_named_md; i++) {
      if (strcmp(m->named_md[i].name, "air.visible") || m->named_md[i].num_ops != 1)
         continue;
      const struct air_md *f = m->named_md[i].ops[0]; /* {function, outputs, inputs, ..., stitching info} */
      for (unsigned j = 0; f && f->kind == AIR_MD_NODE && j < f->num_ops; j++)
         if (md_text(md_node(f, j), 0) && !strcmp(md_text(md_node(f, j), 0), "air.stitching_info"))
            info = md_node(f, j);
   }
   if (!info || info->num_ops < 2)
      return; /* not [[stitchable]]: Metal has no reflection of it either */
   const struct air_md *r = md_node(info, 1); /* {"air.stitching_type", type, ...}; null: void */
   if (r)
      type_lines(o, md_node(r, 1), 0, 0, 0, 0, NULL, false);
   else
      line(o, 0, 0, 0, DT_VOID, 0, NULL, NULL);
   for (unsigned i = 2; i < info->num_ops && !o->why; i++) {
      const struct air_md *a = md_node(info, i); /* {"air.stitching_argument", {"air.stitching_type", ...}, name} */
      const struct air_md *t = md_node(md_node(a, 1), 1);
      const char *k = md_text(t, 0), *how = md_text(t, 5);
      const bool block = k && !strcmp(k, "air.imageblock_type");
      const unsigned type = data_type(block ? md_node(t, 5) : t);
      unsigned access = 0;
      if (type == DT_TEXTURE)
         access = how && !strcmp(how, "write") ? 2 : how && !strcmp(how, "read_write") ? 1 : 0;
      type_lines(o, block ? md_node(t, 5) : t, 0,
                 block ? ARG_IMAGEBLOCK : type == DT_TEXTURE ? ARG_TEXTURE : type == DT_SAMPLER ? ARG_SAMPLER
                 : type == DT_POINTER ? ARG_REFERENCE : type == DT_STRUCT ? ARG_STRUCT : ARG_VALUE,
                 access, 0, md_text(a, 2), block);
   }
}

size_t
mm_function_reflection(const NmbFunction *fn, char *text, size_t size)
{
   const struct mm_air_function *f = mm_function_air(fn);
   struct out o = {text, size, 0, NULL};
   if (size)
      text[0] = 0;
   if (!f || mm_air_function_type(f) != 5)
      return 0;
   void *ctx = ralloc_context(NULL);
   size_t length;
   const void *code = mm_air_function_bitcode(f, &length);
   const char *error = NULL;
   const struct air_module *m = air_module_shared(ctx, code, length, &error);
   if (m)
      visible_lines(&o, m);
   else
      o.why = "an unreadable module";
   if (o.why) { /* said before the module goes: WHY may be its text */
      mm_set_error("mali-metal: not supported: reflection of function %s: %s", mm_air_function_name(f), o.why);
      o.length = 0;
      if (size)
         text[0] = 0;
   }
   if (!o.length && !o.why)
      mm_set_error("mali-metal: function %s is not stitchable", mm_air_function_name(f));
   ralloc_free(ctx);
   return o.length;
}
