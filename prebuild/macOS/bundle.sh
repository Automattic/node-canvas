build=build/Release

# remove the big artifacts we will not use.
rm -r build/Release/.deps
rm -r build/Release/obj.target

# macpack cannot resolve @rpath dependencies, including Brotli's libraries.
# Supply Homebrew's library directory for dependencies without a usable rpath.
printf 'quit\n' | dylibbundler -b -x "$build/canvas.node" -d "$build" \
  -p '@loader_path/' -s "$(brew --prefix)/lib/"

# Fail before publishing if any non-system dependency was not bundled or
# still resolves outside the bundle.
for file in "$build/canvas.node" "$build/"*.dylib; do
  dependencies=$(otool -L "$file")
  while IFS= read -r dependency; do
    case "$dependency" in
      /usr/lib/*|/System/Library/*) ;;
      @loader_path/*)
        if [ ! -f "$build/${dependency#@loader_path/}" ]; then
          echo "Missing bundled dependency $dependency referenced by $file" >&2
          exit 1
        fi
        ;;
      *)
        echo "Unbundled dependency $dependency referenced by $file" >&2
        exit 1
        ;;
    esac
  done < <(printf '%s\n' "$dependencies" | sed -n '2,$s/^[[:space:]]*\(.*\) (compatibility version .*/\1/p')
done

