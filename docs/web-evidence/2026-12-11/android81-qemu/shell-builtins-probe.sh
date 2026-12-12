found=
while IFS= read -r line; do
  case "$line" in
    ro.build.version.release=*) echo "$line"; found=1; break;;
  esac
done < /system/build.prop
[ "$found" = 1 ] || exit 41
echo ANDROID81_SHELL_OK
exit 0
