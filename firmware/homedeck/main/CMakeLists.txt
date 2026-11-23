# --- El guardia del secrets.h ------------------------------------------------
#
# secrets.h esta en .gitignore, asi que un clon nuevo NO lo tiene. El codigo lo
# incluye con __has_include, de modo que sin el todo compila igual, sin un solo
# warning... y produce un binario que conecta al broker ANONIMO. Con el ACL
# puesto, eso significa que el boton de apagar el PC deja de funcionar y NADA
# lo reporta: ni el build, ni el reloj, ni el broker.
#
# Ya casi muerde dos veces. Mejor que falle el build, que se arregla copiando
# un archivo, a que falle el aparato en silencio dentro de una semana.
if(NOT EXISTS "${CMAKE_CURRENT_LIST_DIR}/secrets.h")
    message(FATAL_ERROR
        "Falta main/secrets.h.\n"
        "  Traelo del servidor (no muestra ninguna clave):\n"
        "      ./armar-claves.sh\n"
        "  Sin el, el binario compila pero conecta al broker sin credenciales,\n"
        "  y con el ACL puesto el boton de apagar el PC no hace nada.\n"
        "  Detalle en firmware/homedeck/README.md.")
endif()

# El archivo puede existir con las credenciales comentadas, que es el estado en
# que viene la plantilla. Eso es legitimo -un broker sin auth- pero en ESTA casa
# no lo es, asi que avisa sin cortar el build.
file(READ "${CMAKE_CURRENT_LIST_DIR}/secrets.h" _homedeck_secrets)
string(REGEX MATCH "\n[ \t]*#[ \t]*define[ \t]+MQTT_USER" _homedeck_tiene_user "\n${_homedeck_secrets}")
if(_homedeck_tiene_user STREQUAL "")
    message(WARNING
        "main/secrets.h no define MQTT_USER: el reloj va a conectar anonimo.\n"
        "  Todo va a andar menos el boton de apagar el PC, porque el ACL del\n"
        "  broker le niega labo/nodo/+/cmd a los anonimos. Y no avisa: falla\n"
        "  en silencio.")
endif()

idf_component_register(SRCS "main.c"
                            "bsp.c"
                            "qmi8658.c"
                            "wifi_manager.c"
                            "mqtt_hub.c"
                            "ha_service.c"
                            "ha_texto.c"
                            "rele_directo.c"
                            "alert_service.c"
                            "self_node.c"
                            "ota_server.c"
                            "ui_menu.c"
                            "ui_home.c"
                            "mascota.c"
                            "mascotas/cuerpo_sushi.c"
                            "mascotas/cuerpo_rana_sushi.c"
                            "mascotas/cuerpo_completo.c"
                            "ui_theme.c"
                            "ui_notify.c"
                            "modo_juego.c"
                            "aviso_apagado.c"
                            "buenos_dias.c"
                            "foco.c"
                            "ui_power.c"
                            "ui_rotacion.c"
                            "ui_textinput.c"
                            "tools.c"
                            "tools/tool_casa.c"
                            "tools/tool_historial.c"
                            "tools/tool_foco.c"
                            "tools/tool_luces.c"
                            "tools/tool_escenas.c"
                            "tools/tool_pc.c"
                            "tools/tool_rendimiento.c"
                            "tools/tool_ajustes.c"
                            "tools/tool_wifi.c"
                            "tools/tool_wifiscan.c"
                            "tools/font_text_16.c"
                       # ../../comun: el formato del camino directo, que
                       # comparte con el rele (firmware/comun).
                       INCLUDE_DIRS "." "../../comun"
                       )
