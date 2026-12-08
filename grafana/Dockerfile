# Grafana OSS com o plugin Business Forms embutido (formulários de registro
# de impressões e ventilações, que gravam no banco pela fonte de dados
# "Eventos (escrita)").
#
# O plugin fica numa pasta da imagem, e não em /var/lib/grafana: aquela pasta
# é o volume grafana-data, que esconderia o que a imagem pusesse lá. Embutido
# na imagem, o plugin não é baixado a cada partida do contêiner (importante no
# Azure Container Apps com scale-to-zero) e a versão fica fixa.
#
# Business Forms 6.3.1 é a última versão que aceita o Grafana 11 (as
# seguintes exigem >= 12.3.0). Ao atualizar o Grafana, atualize e teste o
# plugin junto.
FROM grafana/grafana-oss:11.3.0

ENV GF_PATHS_PLUGINS=/var/lib/grafana-plugins
USER root
RUN mkdir -p /var/lib/grafana-plugins \
 && grafana cli --pluginsDir /var/lib/grafana-plugins plugins install volkovlabs-form-panel 6.3.1 \
 && chown -R grafana:root /var/lib/grafana-plugins
USER grafana
