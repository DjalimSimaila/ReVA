# Raccourcis depuis la racine : `make docs` -> build/doc/html/index.html
# (le build du projet reste fait par CMake : mkdir build && cd build && cmake .. && make)
.PHONY: docs
docs:
	@command -v doxygen >/dev/null || { echo "doxygen introuvable : installe-le (nix-shell -p doxygen graphviz / brew install doxygen)"; exit 1; }
	doxygen Doxyfile
	@echo "Documentation : build/doc/html/index.html"
