project('shiny-chainsaw', 'c',
  version: '0.2.2',
  license: 'MIT',
  meson_version: '>= 0.63.0',
  default_options: [
    'c_std=c11',
    'buildtype=debugoptimized',
    'warning_level=3',
    'werror=false',
  ],
)

cc = meson.get_compiler('c')
add_project_arguments(cc.get_supported_arguments([
  '-Wall',
  '-Wextra',
  '-Wpedantic',
  '-Wshadow',
  '-Wconversion',
]), language: 'c')

gtkdep = dependency('gtk+-3.0', version: '>= 3.24')

# One source of truth for the version in the sources: everything that
# displays it includes the generated config.h instead of hardcoding a string.
conf_data = configuration_data()
conf_data.set_quoted('MD_VERSION', meson.project_version())
configure_file(output: 'config.h', configuration: conf_data)

# Diagram backends are optional: without them, fences fall back to code blocks.
graphviz_deps = []
graphviz_gvc = dependency('libgvc', required: false)
graphviz_cgraph = dependency('libcgraph', required: false)
if graphviz_gvc.found() and graphviz_cgraph.found()
  graphviz_deps = [graphviz_gvc, graphviz_cgraph]
  add_project_arguments('-DHAVE_GRAPHVIZ=1', language: 'c')
endif

pikchr_deps = [cc.find_library('m', required: false)]
librsvg_dep = dependency('librsvg-2.0', required: false)
if librsvg_dep.found()
  pikchr_deps += [librsvg_dep]
  add_project_arguments('-DHAVE_PIKCHR=1', language: 'c')
endif

# Vendored generated C89 source; keep it out of the project warning set.
pikchr_lib = static_library('pikchr', 'src/pikchr.c', c_args: ['-w'],
  include_directories: include_directories('src'))

# Lint target (formatting + static analysis). Requires clang-format and/or
# clang-tidy to be installed; skips whichever tool is missing.
run_target('lint',
  command: [find_program('sh'), files('scripts/lint.sh')])

install_data('data/io.github.Fate1099.shiny-chainsaw.desktop',
  install_dir: get_option('datadir') / 'applications')
install_data('data/icons/io.github.Fate1099.shiny-chainsaw.svg',
  install_dir: get_option('datadir') / 'icons/hicolor/scalable/apps')
install_data('data/io.github.Fate1099.shiny-chainsaw.gschema.xml',
  install_dir: get_option('datadir') / 'glib-2.0' / 'schemas')

install_data('man/shiny-chainsaw.1',
  install_dir: get_option('mandir') / 'man1')

subdir('src')
subdir('tests')