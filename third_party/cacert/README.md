# CA root certificates

`cacert.pem` is the bundle of CA root certificates that the curl project extracts from Mozilla's list
(https://curl.se/docs/caextract.html, MPL-2.0). PS Export Bridge checks HTTPS servers against it. The date of the extract
stands in the file's head; replace the file with a newer one from that page when roots change.
