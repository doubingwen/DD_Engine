file(COPY "${ASSET_SOURCE}/models" "${ASSET_SOURCE}/environment" "${ASSET_SOURCE}/startup-scenes.txt"
    DESTINATION "${ASSET_DESTINATION}"
    PATTERN "flight_helmet" EXCLUDE)
