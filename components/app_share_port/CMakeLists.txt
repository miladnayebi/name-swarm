# Board build only; the simulator lists share_blob.c and share_port_host.c in game.sim.json.
idf_component_register(SRCS "share_blob.c" "share_port_idf.c" "share_wifi_idf.c" "share_media_idf.c" "share_bt_idf.c" "obex.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "private"
    REQUIRES app_game app_share_media
    PRIV_REQUIRES bt esp_wifi esp_netif esp_event esp_http_server nvs_flash esp_mosaico_app_recovery esp_timer
                  espressif__qrcode log)
