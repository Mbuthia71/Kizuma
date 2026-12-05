FROM ubuntu:22.04

# Install build dependencies
RUN apt-get update && apt-get install -y \
    gcc \
    make \
    libssl-dev \
    && rm -rf /var/lib/apt/lists/*

# Copy source code
COPY . /kizuma
WORKDIR /kizuma

# Build Kizuma
RUN make

# Create config directory
RUN mkdir -p /etc/kizuma

# Copy default config
COPY kizuma.conf /etc/kizuma/kizuma.conf

# Expose ports
EXPOSE 8080 8443

# Run Kizuma
CMD ["./kizuma", "-c", "/etc/kizuma/kizuma.conf"]
