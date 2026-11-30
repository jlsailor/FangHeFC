FROM python:3.13-alpine
ENV PYTHONDONTWRITEBYTECODE=1 PYTHONUNBUFFERED=1 DEMO_FILE=/app/StarTrail.nes
WORKDIR /app
COPY nas/vendor/ /tmp/packages/
RUN pip install --no-index --no-cache-dir --find-links=/tmp/packages waitress==3.0.2 && rm -rf /tmp/packages
COPY nas/server.py nas/romzip.py ./
COPY nas/static/ ./static/
COPY demo/StarTrail.nes ./
COPY LICENSE core/Authors ./licenses/
RUN mkdir -p /data /roms && chown 1000:1000 /data && chmod 750 /data && chmod -R a+rX /app
USER 1000:1000
EXPOSE 8080
ENTRYPOINT ["python", "server.py"]
