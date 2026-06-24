


# Автоматический запуск интеграционных тестов
test: $(TARGET)
	@echo "[*] Запуск инфраструктуры тестирования..."
	python3 tests/mock_server.py > /dev/null 2>&1 & \
	BACKGROUND_PID=$$! ; \
	sleep 1 ; \
	echo "[*] Запуск C-клиента async_client..." ; \
	./async_client ; \
	echo "[*] Тестирование завершено. Очистка фоновых процессов..." ; \
	kill $$BACKGROUND_PID 2>/dev/null || true

.PHONY: all clean test






