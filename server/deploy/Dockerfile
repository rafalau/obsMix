# obsMix Video Call server (signaling + guest page). Built from the server/ folder.
FROM node:22-alpine
WORKDIR /app
COPY package.json package-lock.json ./
RUN npm ci --omit=dev
COPY server.js ./
COPY public ./public
USER node
EXPOSE 8090
CMD ["node", "server.js"]
