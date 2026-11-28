# the update server the clients start with: $E6OTA_URL, else ota/server.url
e6ota_url(){
	local u="${E6OTA_URL:-$(head -n1 "$CFW/ota/server.url" 2>/dev/null)}"
	if ! [[ "$u" =~ ^http://[A-Za-z0-9.-]+(:[0-9]+)?/([!-~]*/)?$ ]]; then
		echo "e6ota: bad server url '$u' (http://host[:port]/path/, in ota/server.url or E6OTA_URL)" >&2
		return 1
	fi
	echo "$u"
}
