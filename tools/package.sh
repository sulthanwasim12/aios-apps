#!/bin/sh
# Build packages/<id>-<ver>.tar.gz and catalog.txt into the repo folder $1
set -e
R=${1:?repo dir}
mkdir -p $R/packages
T=$(mktemp -d)
printf '# AIOS app catalog v1: id\tversion\tsha256\tsize\ticon\tname\tdescription\n' > $T/catalog.txt
while IFS="$(printf '\t')" read -r id ver icon name desc; do
	[ -n "$id" ] || continue
	if [ ! -f $R/packages/$id-$ver.tar.gz ]; then	# published packages never change: bump the version instead
	mkdir -p $T/$id
	cp out/$id $T/$id/run
	printf 'name=%s\nversion=%s\nicon=%s\ndescription=%s\n' "$name" "$ver" "$icon" "$desc" > $T/$id/app.conf
	chmod 755 $T/$id/run; chmod 644 $T/$id/app.conf
	(cd $T && tar --sort=name --mtime='2026-12-28 00:00Z' --owner=0 --group=0 --numeric-owner -cf - $id/app.conf $id/run | gzip -n -9 > $R/packages/$id-$ver.tar.gz)
	fi
	sha=$(sha256sum $R/packages/$id-$ver.tar.gz | cut -d' ' -f1)
	size=$(stat -c %s $R/packages/$id-$ver.tar.gz)
	printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\n' "$id" "$ver" "$sha" "$size" "$icon" "$name" "$desc" >> $T/catalog.txt
done < meta.txt
cp $T/catalog.txt $R/catalog.txt
rm -rf $T
cat $R/catalog.txt
